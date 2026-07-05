#include "codegen.h"

#include "SolsScope.h"

#include <groundvm.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "../lexer/lexer.h"
#include "../lexer/SolsType.h"
#include "../parser/parser.h"
#include "../parser/SolsNode.h"
#include "../typeparser/typeparser.h"
#include "../include/estr.h"
#include "../include/uthash.h"
#include "../include/ansii.h"
#include "../include/list.h"

UseList(charptr);

#ifndef _WIN32
#include <libgen.h>
#include <unistd.h>
#endif

extern char* fileDir;

// FIXME show multiple lines for the error
char* createCodegenError(SolsNode* node, char* what) {
    if (node->line.content == NULL) {
        return what;
    }
    Estr err = CREATE_ESTR(ESC_BOLD ESC_RED_FG "error: " ESC_RESET ESC_BOLD);
    APPEND_ESTR(err, what);
    APPEND_ESTR(err, "\n" ESC_RESET);
    APPEND_ESTR(err, ESC_CYAN_FG "-> " ESC_RESET);
    APPEND_ESTR(err, "on line ");

    char line_buf[16];
    snprintf(line_buf, sizeof(line_buf), "%zu", node->line.num);
    APPEND_ESTR(err, line_buf);
    APPEND_ESTR(err, "\n\n");

    APPEND_ESTR(err, node->line.content);
    APPEND_ESTR(err, "\n");

    return err.str;
}

static ResultType(SolsType, charptr) resolveValueType(SolsType* type, SolsScope* scope) {
    if (type == NULL) {
        return Error(SolsType, charptr, "Type is null");
    }
    if (type->type == STT_FUN) {
        ResultType(SolsType, charptr) copiedResult = copySolsType(type);
        if (copiedResult.error) {
            return copiedResult;
        }
        SolsType resolved = copiedResult.as.success;
        if (resolved.returnType != NULL && resolved.returnType->type != STT_NONE) {
            ResultType(SolsType, charptr) resReturn = resolveValueType(resolved.returnType, scope);
            if (resReturn.error) {
                return resReturn;
            }
            *resolved.returnType = resReturn.as.success;
        }
        for (size_t i = 0; i < resolved.children.count; i++) {
            ResultType(SolsType, charptr) resParam = resolveValueType(&resolved.children.at[i].type, scope);
            if (resParam.error) {
                return resParam;
            }
            resolved.children.at[i].type = resParam.as.success;
        }
        return Success(SolsType, charptr, resolved);
    }
    if (type->identifierType == NULL) {
        if (type->type == STT_TEMPLATE && !type->metadata.isGenericStruct) {
            SolsType resolved = *type;
            resolved.type = STT_OBJECT;
            return Success(SolsType, charptr, resolved);
        }
        return Success(SolsType, charptr, *type);
    }

    if (type->metadata.isGenericField) {
        return Success(SolsType, charptr, *type);
    }

    if (type->type != STT_UNKNOWN && type->type != STT_GENERIC &&
        !(type->type == STT_OBJECT && type->children.count == 0)) {
        return Success(SolsType, charptr, *type);
    }

    // If this identified type already has concrete children (from generic
    // resolution), don't re-resolve from the scope — the caller already has
    // the concrete version.
    if (type->children.count > 0) {
        return Success(SolsType, charptr, *type);
    }

    char* typeName = type->identifierType;
    bool isGeneric = (type->type == STT_GENERIC);
    Estr mangledName;
    if (isGeneric) {
        mangledName = CREATE_ESTR(type->identifierType);
        APPEND_ESTR(mangledName, "_SOLS_GENERIC_");
        for (size_t i = 0; i < type->genericChildren.count; i++) {
            ResultType(GroundArg, charptr) arg = createGroundArgFromSolsType(&type->genericChildren.at[i], scope);
            if (arg.error) {
                DESTROY_ESTR(mangledName);
                return Error(SolsType, charptr, arg.as.error);
            }
            APPEND_ESTR(mangledName, arg.as.success.value.refName);
            APPEND_ESTR(mangledName, "_");
        }
        typeName = mangledName.str;
    }

    SolsVariable* var = findSolsVariable(scope, typeName);
    if (var == NULL) {
        Estr estr = CREATE_ESTR("Unable to find type ");
        APPEND_ESTR(estr, typeName);
        if (isGeneric) {
            DESTROY_ESTR(mangledName);
        }
        return Error(SolsType, charptr, estr.str);
    }

    ResultType(SolsType, charptr) resolvedResult = copySolsType(&var->typeinfo);
    if (resolvedResult.error) {
        if (isGeneric) {
            DESTROY_ESTR(mangledName);
        }
        return Error(SolsType, charptr, resolvedResult.as.error);
    }
    SolsType resolved = resolvedResult.as.success;
    if (resolved.type == STT_TEMPLATE) {
        resolved.type = STT_OBJECT;
        if (resolved.children.count > 0 &&
            resolved.children.at[resolved.children.count - 1].name != NULL &&
            strcmp(resolved.children.at[resolved.children.count - 1].name, "constructor") == 0) {
            resolved.children.count--;
        }
    }

    resolved.identifierType = typeName;

    if (resolved.type == STT_OBJECT && resolved.metadata.isEnum) {
        return Success(SolsType, charptr, ({
            ResultType(SolsType, charptr) _result = createSolsType(STT_INT);
            if (_result.error) {
                return Error(SolsType, charptr, _result.as.error);
            }
            _result.as.success;
        }));
    }

    return Success(SolsType, charptr, resolved);
}

ResultType(SolsType, charptr) getNodeType(SolsNode* node, SolsScope* scope) {
    switch (node->type) {
        case SNT_PUTS:
        case SNT_IF:
        case SNT_ELSE:
        case SNT_WHILE:
        case SNT_CODE_BLOCK:
        case SNT_STRUCT:
        case SNT_RETURN: {
            return Error(SolsType, charptr, "Specified node does not return data");
        }
        case SNT_OP_SET: {
            if (node->children.count < 2) {
                return Error(SolsType, charptr, "Not enough children to determine type");
            }
            ResultType(SolsType, charptr) type = getNodeType(&node->children.at[0], scope);
            if (type.error) {
                return Error(SolsType, charptr, type.as.error);
            }
            return Success(SolsType, charptr, type.as.success);
        }
        case SNT_OP_ADD: {
            if (node->children.count < 2) {
                return Error(SolsType, charptr, "Not enough children to determine type");
            }

            ResultType(SolsType, charptr) leftType = getNodeType(&node->children.at[0], scope);
            if (leftType.error) {
                return Error(SolsType, charptr, leftType.as.error);
            }
            if (leftType.as.success.metadata.isGenericField) {
                return Success(SolsType, charptr, leftType.as.success);
            }
            ResultType(SolsType, charptr) rightType = getNodeType(&node->children.at[1], scope);
            if (rightType.error) {
                return Error(SolsType, charptr, rightType.as.error);
            }
            if (rightType.as.success.metadata.isGenericField) {
                return Success(SolsType, charptr, rightType.as.success);
            }

            if (!(leftType.as.success.type == STT_INT || leftType.as.success.type == STT_DOUBLE || leftType.as.success.type == STT_STRING)) {
                return Error(SolsType, charptr, "Cannot add left type");
            }
            if (!(rightType.as.success.type == STT_INT || rightType.as.success.type == STT_DOUBLE || rightType.as.success.type == STT_STRING)) {
                return Error(SolsType, charptr, "Cannot add right type");
            }

            if (leftType.as.success.type == rightType.as.success.type) {
                return Success(SolsType, charptr, leftType.as.success);
            }

            if ((leftType.as.success.type == STT_INT && rightType.as.success.type == STT_DOUBLE) || (leftType.as.success.type == STT_DOUBLE && rightType.as.success.type == STT_INT)) {
                ResultType(SolsType, charptr) type = createSolsType(STT_DOUBLE);
                if (type.error) {
                    return Error(SolsType, charptr, type.as.error);
                }
                return Success(SolsType, charptr, type.as.success);
            }
            return Error(SolsType, charptr, "Cannot add these types together");
        }
        case SNT_OP_MUL:
        case SNT_OP_DIV:
        case SNT_OP_SUB: {
            if (node->children.count < 2) {
                return Error(SolsType, charptr, "Not enough children to determine type");
            }

            ResultType(SolsType, charptr) leftType = getNodeType(&node->children.at[0], scope);
            if (leftType.error) {
                return Error(SolsType, charptr, leftType.as.error);
            }
            if (leftType.as.success.metadata.isGenericField) {
                return Success(SolsType, charptr, leftType.as.success);
            }
            ResultType(SolsType, charptr) rightType = getNodeType(&node->children.at[1], scope);
            if (rightType.error) {
                return Error(SolsType, charptr, rightType.as.error);
            }
            if (rightType.as.success.metadata.isGenericField) {
                return Success(SolsType, charptr, rightType.as.success);
            }

            if (!(leftType.as.success.type == STT_INT || leftType.as.success.type == STT_DOUBLE)) {
                return Error(SolsType, charptr, "Cannot operate on left type");
            }
            if (!(rightType.as.success.type == STT_INT || rightType.as.success.type == STT_DOUBLE)) {
                return Error(SolsType, charptr, "Cannot operate on right type");
            }

            if (leftType.as.success.type == rightType.as.success.type) {
                return Success(SolsType, charptr, leftType.as.success);
            }

            ResultType(SolsType, charptr) type = createSolsType(STT_DOUBLE);
            if (type.error) {
                return Error(SolsType, charptr, type.as.error);
            }
            return Success(SolsType, charptr, type.as.success);
        }
        case SNT_OP_EQUAL:
        case SNT_OP_INEQUAL: {
            if (node->children.count < 2) {
                return Error(SolsType, charptr, "Not enough children to determine type");
            }

            ResultType(SolsType, charptr) leftType = getNodeType(&node->children.at[0], scope);
            if (leftType.error) {
                return Error(SolsType, charptr, leftType.as.error);
            }
            if (leftType.as.success.metadata.isGenericField) {
                return Success(SolsType, charptr, leftType.as.success);
            }
            ResultType(SolsType, charptr) rightType = getNodeType(&node->children.at[1], scope);
            if (rightType.error) {
                return Error(SolsType, charptr, rightType.as.error);
            }
            if (rightType.as.success.metadata.isGenericField) {
                return Success(SolsType, charptr, rightType.as.success);
            }

            if (leftType.as.success.type == STT_FUN || leftType.as.success.type == STT_TEMPLATE || leftType.as.success.type == STT_OBJECT) {
                return Error(SolsType, charptr, "Cannot compare with left type");
            }

            if (rightType.as.success.type == STT_FUN || rightType.as.success.type == STT_TEMPLATE || rightType.as.success.type == STT_OBJECT) {
                return Error(SolsType, charptr, "Cannot compare with right type");
            }

            if (leftType.as.success.type == rightType.as.success.type) {
                return Success(SolsType, charptr, {STT_BOOL});
            }
            if ((leftType.as.success.type == STT_INT && rightType.as.success.type == STT_DOUBLE) || (rightType.as.success.type == STT_INT && leftType.as.success.type == STT_DOUBLE)) {
                return Success(SolsType, charptr, {STT_BOOL});
            }

            return Error(SolsType, charptr, "");
        }
        case SNT_OP_GREATER:
        case SNT_OP_LESSER:
        case SNT_OP_EQGREATER:
        case SNT_OP_EQLESSER: {
            if (node->children.count < 2) {
                return Error(SolsType, charptr, "Not enough children to determine type");
            }

            ResultType(SolsType, charptr) leftType = getNodeType(&node->children.at[0], scope);
            if (leftType.error) {
                return Error(SolsType, charptr, leftType.as.error);
            }
            if (leftType.as.success.metadata.isGenericField) {
                return Success(SolsType, charptr, leftType.as.success);
            }
            ResultType(SolsType, charptr) rightType = getNodeType(&node->children.at[1], scope);
            if (rightType.error) {
                return Error(SolsType, charptr, rightType.as.error);
            }
            if (rightType.as.success.metadata.isGenericField) {
                return Success(SolsType, charptr, rightType.as.success);
            }

            if (!(leftType.as.success.type == STT_INT || leftType.as.success.type == STT_DOUBLE)) {
                return Error(SolsType, charptr, "Cannot compare with left type");
            }

            if (!(rightType.as.success.type == STT_INT || rightType.as.success.type == STT_DOUBLE)) {
                return Error(SolsType, charptr, "Cannot compare with right type");
            }
            return Success(SolsType, charptr, STT_BOOL);
        }
        case SNT_LITERAL: {
            switch (node->as.literal.type) {
                case SLT_INT: {
                    return Success(SolsType, charptr, {STT_INT});
                }
                case SLT_DOUBLE: {
                    return Success(SolsType, charptr, {STT_DOUBLE});
                }
                case SLT_STRING: {
                    return Success(SolsType, charptr, {STT_STRING});
                }
                case SLT_BOOL: {
                    return Success(SolsType, charptr, {STT_BOOL});
                }
                case SLT_CHAR: {
                    return Success(SolsType, charptr, {STT_CHAR});
                }
            }
            break;
        }
        case SNT_IDENTIFIER: {
            SolsVariable* var = findSolsVariable(scope, node->as.idName);
            if (var == NULL) {
                Estr estr = CREATE_ESTR("Unable to find variable ");
                if (node->as.idName != NULL) {
                    APPEND_ESTR(estr, node->as.idName);
                }
                return Error(SolsType, charptr, estr.str);
            }
            if (var->typeinfo.type == STT_TEMPLATE) {
                return copySolsType(&var->typeinfo);
            }
            return resolveValueType(&var->typeinfo, scope);
        }
        case SNT_LAMBDA:
        case SNT_DEF:
        case SNT_CONSTRUCTOR:
        case SNT_DESTRUCTOR:
        case SNT_DUPLICATOR:
        case SNT_STRUCT_AS: {
            return Success(SolsType, charptr, node->as.type);
        }
        case SNT_FUNCTION_CALL: {
            ResultType(SolsType, charptr) type = getNodeType(&node->children.at[0], scope);
            //SolsVariable* var = findSolsVariable(scope, node->as.idName);
            if (type.error) {
                Estr estr = CREATE_ESTR("Unable to find function ");
                if (node->children.at[0].type == SNT_IDENTIFIER) {
                    APPEND_ESTR(estr, node->children.at[0].as.idName);
                }
                return Error(SolsType, charptr, estr.str);
            }
            if (type.as.success.metadata.isGenericField) {
                return Success(SolsType, charptr, type.as.success);
            }
            if (type.as.success.type != STT_FUN) {
                if (type.as.success.type == STT_TEMPLATE) {
                    SolsType* constructor = NULL;
                    for (size_t i = 0; i < type.as.success.children.count; i++) {
                        if (strcmp(type.as.success.children.at[i].name, "constructor") == 0) {
                            constructor = &type.as.success.children.at[i].type;
                            break;
                        }
                    }
                    if (constructor != NULL) {
                        return Success(SolsType, charptr, *constructor->returnType);
                    }
                }
                Estr estr = CREATE_ESTR(node->as.idName);
                APPEND_ESTR(estr, " is not a callable function");
                return Error(SolsType, charptr, estr.str);
            }
            return resolveValueType(type.as.success.returnType, scope);
        }
        case SNT_EXPR_IN_PAREN: {
            return getNodeType(&node->children.at[node->children.count - 1], scope);
        }
        case SNT_NEW: {
            char* typeName = node->as.type.identifierType;
            if (typeName != NULL) {
                SolsVariable* var = findSolsVariable(scope, typeName);
                if (var != NULL && var->typeinfo.type == STT_OBJECT) {
                    return Error(SolsType, charptr, "Cannot use initialized type on new");
                }
            }
            ResultType(SolsType, charptr) resolvedType = resolveValueType(&node->as.type, scope);
            if (resolvedType.error) {
                return Error(SolsType, charptr, resolvedType.as.error);
            }
            return Success(SolsType, charptr, resolvedType.as.success);
        }
        case SNT_DOT: {
            ResultType(SolsType, charptr) type = getNodeType(&node->children.at[0], scope);
            if (type.error) {
                return Error(SolsType, charptr, type.as.error);
            }
            if (type.as.success.metadata.isGenericField) {
                return Success(SolsType, charptr, type.as.success);
            }
            if (type.as.success.type != STT_OBJECT) {
                const char* typeNames[] = { "INT", "STRING", "DOUBLE", "BOOL", "CHAR", "FUN", "TEMPLATE", "OBJECT", "UNKNOWN", "GENERIC", "NONE" };
                Estr err = CREATE_ESTR("Cannot use dot operator on non-object (actual type: ");
                APPEND_ESTR(err, type.as.success.type <= STT_NONE ? typeNames[type.as.success.type] : "INVALID");
                APPEND_ESTR(err, ", identifier: ");
                APPEND_ESTR(err, type.as.success.identifierType ? type.as.success.identifierType : "NULL");
                APPEND_ESTR(err, ") trying to access member ");
                APPEND_ESTR(err, node->children.at[1].as.idName ? node->children.at[1].as.idName : "NULL");
                APPEND_ESTR(err, " on line ");
                char lineStr[32];
                snprintf(lineStr, 32, "%zu", node->line.num);
                APPEND_ESTR(err, lineStr);
                return Error(SolsType, charptr, err.str);
            }
            ResultType(SolsType, charptr) child = findStructMemberType(&type.as.success, node->children.at[1].as.idName);
            if (child.error) {
                return child;
            }
            if (child.as.success.metadata.isPrivate) {
                return Error(SolsType, charptr, "Member is private, and cannot be accessed outside of object methods");
            }
            return child;
        }
        case SNT_GENERIC_INIT: {
            SolsType* genericType = &node->as.type;
            Estr typeName = CREATE_ESTR(genericType->identifierType);
            APPEND_ESTR(typeName, "_SOLS_GENERIC_");
            for (size_t i = 0; i < genericType->genericChildren.count; i++) {
                ResultType(GroundArg, charptr) arg = createGroundArgFromSolsType(&genericType->genericChildren.at[i], scope);
                if (arg.error) {
                    return Error(SolsType, charptr, arg.as.error);
                }
                APPEND_ESTR(typeName, arg.as.success.value.refName);
                APPEND_ESTR(typeName, "_");
            }
            SolsVariable* variable = findSolsVariable(scope, typeName.str);
            if (variable == NULL) {
                return Error(SolsType, charptr, "Unable to find created variable (this should not happen)");
            }
            return Success(SolsType, charptr, variable->typeinfo);
        }
        case SNT_AS: {
            ResultType(SolsType, charptr) leftType = getNodeType(&node->children.at[0], scope);
            if (leftType.error) {
                return Error(SolsType, charptr, leftType.as.error);
            }
            SolsType rightType = ({
                ResultType(SolsType, charptr) _result = resolveValueType(&node->children.at[1].as.type, scope);
                if (_result.error) {
                    return Error(SolsType, charptr, _result.as.error);
                }
                _result.as.success;
            });
            switch (leftType.as.success.type) {
                case STT_INT:
                case STT_STRING:
                case STT_CHAR: {
                    switch (rightType.type) {
                        case STT_INT:
                        case STT_DOUBLE:
                        case STT_STRING:
                        case STT_BOOL:
                        case STT_CHAR: {
                            return Success(SolsType, charptr, rightType);
                        }
                        default: {
                            return Error(SolsType, charptr, "Cannot use 'as' on incompatible types");
                        }
                    }
                }
                case STT_DOUBLE:
                case STT_BOOL: {
                    switch (rightType.type) {
                        case STT_INT:
                        case STT_DOUBLE:
                        case STT_STRING:
                        case STT_BOOL: {
                            return Success(SolsType, charptr, rightType);
                        }
                        default: {
                            return Error(SolsType, charptr, "Cannot use 'as' on incompatible types");
                        }
                    }
                }
                case STT_FUN:
                    return Error(SolsType, charptr, "Cannot use 'as' on function");
                case STT_TEMPLATE: {
                    return Error(SolsType, charptr, "Cannot use 'as' on template");
                }
                case STT_OBJECT: {
                    Estr methodName = CREATE_ESTR("");
                    if (rightType.identifierType != NULL) {
                        methodName = CREATE_ESTR(rightType.identifierType);
                    } else {
                        switch (rightType.type) {
                            case STT_INT:
                                methodName = CREATE_ESTR("int");
                                break;
                            case STT_STRING:
                                methodName = CREATE_ESTR("string");
                                break;
                            case STT_DOUBLE:
                                methodName = CREATE_ESTR("double");
                                break;
                            case STT_BOOL:
                                methodName = CREATE_ESTR("bool");
                                break;
                            case STT_CHAR:
                                methodName = CREATE_ESTR("char");
                                break;
                            case STT_FUN:
                            case STT_TEMPLATE:
                            case STT_OBJECT:
                            case STT_UNKNOWN:
                            case STT_NONE:
                                // FIXME handle anonymous stuff later
                                return Error(SolsType, charptr, "FIXME anonymous types are not yet implemented");
                                break;
                        }
                    }
                    APPEND_ESTR(methodName, "_SOLS_AS");

                    bool found = false;
                    for (size_t i = 0; i < leftType.as.success.children.count; i++) {
                        if (strcmp(leftType.as.success.children.at[i].name, methodName.str) == 0) {
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        return Error(SolsType, charptr, "Cannot find method for converting to specified type");
                    }
                    return Success(SolsType, charptr, rightType);
                    break;
                }
                case STT_UNKNOWN: {
                    return Error(SolsType, charptr, "Cannot use 'as' on unknown type");
                }
                case STT_GENERIC: {
                    return Success(SolsType, charptr, node->as.type);
                }
                case STT_NONE: {
                    return Error(SolsType, charptr, "Cannot use 'as' on none");
                }
            }

            return Error(SolsType, charptr, "Cannot use 'as' on incompatible types");

        }
        case SNT_SIZE_OF: {
            ResultType(SolsType, charptr) type = getNodeType(&node->children.at[0], scope);
            if (type.error) {
                return type;
            }
            switch (type.as.success.type) {
                case STT_OBJECT: {
                    SolsType* field = NULL;
                    for (size_t i = 0; i < type.as.success.children.count; i++) {
                        if (strcmp("size", type.as.success.children.at[i].name) == 0) {
                            field = &type.as.success.children.at[i].type;
                        }
                    }

                    if (field == NULL) {
                        return Error(SolsType, charptr, "Object does not have 'size' field");
                    }
                    if (field->type != STT_INT) {
                        return Error(SolsType, charptr, "Object field 'size' must be type int to use sizeof operator");
                    }
                    return createSolsType(STT_INT);
                }
                case STT_STRING: {
                    return createSolsType(STT_INT);
                }
                default: {
                    return Error(SolsType, charptr, "Cannot use 'sizeof' on incompatible type");
                }
            }
        }
        case SNT_TYPE: {
            return Success(SolsType, charptr, node->as.type);
        }
        default: break;
    }
    return Error(SolsType, charptr, "Not yet implemented");
}

static inline ResultType(GroundProgram, charptr) generateLiteralNode(SolsNode* node, SolsScope* scope) {
    // We don't even need to do anything lmao
    return Success(GroundProgram, charptr, groundCreateProgram());
}

static void renameTypeReferences(SolsType* type, char* oldName, char* newName) {
    if (type == NULL) return;
    if (type->identifierType != NULL && strcmp(type->identifierType, oldName) == 0) {
        type->identifierType = strdup(newName);
    }
    for (size_t i = 0; i < type->children.count; i++) {
        renameTypeReferences(&type->children.at[i].type, oldName, newName);
    }
    if (type->returnType != NULL && type->returnType->type != STT_NONE) {
        renameTypeReferences(type->returnType, oldName, newName);
    }
}

static void renameNodeTypeReferences(SolsNode* node, char* oldName, char* newName) {
    if (node == NULL) return;
    switch (node->type) {
        case SNT_TYPE:
        case SNT_LAMBDA:
        case SNT_DEF:
        case SNT_CONSTRUCTOR:
        case SNT_DESTRUCTOR:
        case SNT_DUPLICATOR:
        case SNT_NEW:
        case SNT_STRUCT_AS:
            renameTypeReferences(&node->as.type, oldName, newName);
            break;
        default:
            break;
    }
    for (size_t i = 0; i < node->children.count; i++) {
        renameNodeTypeReferences(&node->children.at[i], oldName, newName);
    }
}

static inline ResultType(GroundProgram, charptr) generatePutsNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 1) {
        return Error(GroundProgram, charptr, "puts requires arguments");
    }
    GroundInstruction inst = groundCreateInstruction(PRINTLN);
    for (size_t i = 0; i < node->children.count; i++) {
        // Validate arg
        ResultType(SolsType, charptr) type = getNodeType(&node->children.at[i], scope);
        if (type.error) {
            return Error(GroundProgram, charptr, type.as.error);
        }
        groundAddReferenceToInstruction(&inst, node->children.at[i].accessArg);
    }
    GroundProgram program = groundCreateProgram();
    groundAddInstructionToProgram(&program, inst);
    return Success(GroundProgram, charptr, program);
}

static inline ResultType(GroundProgram, charptr) generateSetNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 2) {
        return Error(GroundProgram, charptr, "set requires arguments");
    }
    if (node->children.at[0].type == SNT_IDENTIFIER) {
        SolsVariable* var = findSolsVariable(scope, node->children.at[0].as.idName);
        ResultType(SolsType, charptr) type = getNodeType(&node->children.at[1], scope);
        if (type.error) {
            return Error(GroundProgram, charptr, type.as.error);
        }
        if (var == NULL) {
            addVariableToScope(scope, node->children.at[0].as.idName, type.as.success);
        } else {
            if (type.error) {
                return Error(GroundProgram, charptr, type.as.error);
            }
            if (compareTypes(&var->typeinfo, &type.as.success) == false) {
                return Error(GroundProgram, charptr, "Type of variable cannot be changed");
            }
        }

        GroundProgram gp = groundCreateProgram();
        GroundInstruction gi = groundCreateInstruction(SET);
        groundAddReferenceToInstruction(&gi, groundCreateReference(DIRREF, node->children.at[0].as.idName));
        groundAddReferenceToInstruction(&gi, node->children.at[1].accessArg);
        groundAddInstructionToProgram(&gp, gi);

        return Success(GroundProgram, charptr, gp);
    } else if (node->children.at[0].type == SNT_DOT) {
        ResultType(SolsType, charptr) ltype = getNodeType(&node->children.at[0].children.at[0], scope);
        if (ltype.error) {
            return Error(GroundProgram, charptr, ltype.as.error);
        }
        ResultType(SolsType, charptr) rtype = getNodeType(&node->children.at[1], scope);
        if (rtype.error) {
            return Error(GroundProgram, charptr, rtype.as.error);
        }
        ResultType(SolsType, charptr) type = findStructMemberType(&ltype.as.success, node->children.at[0].children.at[1].as.idName);
        if (type.error) {
            return Error(GroundProgram, charptr, type.as.error);
        }
        if (type.as.success.metadata.isPrivate) {
            return Error(GroundProgram, charptr, "Member is private, and cannot be accessed outside of object methods");
        }
        if (type.as.success.metadata.isProtected) {
            return Error(GroundProgram, charptr, "Member is protected, and cannot be modified outside of object methods");
        }
        if (compareTypes(&type.as.success, &rtype.as.success) == false) {
            return Error(GroundProgram, charptr, "Type of member cannot be changed");
        }

        GroundProgram gp = groundCreateProgram();
        GroundInstruction gi = groundCreateInstruction(SETFIELD);

        List(charptr) names = newList(charptr);

        // Handle nested objects
        SolsNode* child = &node->children.at[0];
        for (;;) {
            if (child->type == SNT_DOT) {
                append(names, child->children.at[1].as.idName);
                child = &child->children.at[0];
            } else {
                groundAddReferenceToInstruction(&gi, groundCreateReference(DIRREF, child->as.idName));
                for (size_t i = names.count - 1; i > 0; i--) {
                    groundAddReferenceToInstruction(&gi, groundCreateReference(DIRREF, *get(names, i)));
                }
                destroy(names);
                groundAddReferenceToInstruction(&gi, groundCreateReference(DIRREF, node->children.at[0].children.at[1].as.idName));
                break;
            }
        }

        groundAddReferenceToInstruction(&gi, node->children.at[1].accessArg);
        groundAddInstructionToProgram(&gp, gi);
        return Success(GroundProgram, charptr, gp);
    } else {
        return Error(GroundProgram, charptr, "set requires an identifier before '='");
    }
}

static inline ResultType(GroundProgram, charptr) generateAddNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 2) {
        return Error(GroundProgram, charptr, "add requires arguments");
    }

    // Use this function for type checking
    ResultType(SolsType, charptr) type = getNodeType(node, scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    GroundProgram gp = groundCreateProgram();
    GroundInstruction add = groundCreateInstruction(ADD);
    groundAddReferenceToInstruction(&add, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&add, node->children.at[1].accessArg);

    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for temporary identifier in add");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_ADD_%zu", scope->tmpCounter++);

    groundAddReferenceToInstruction(&add, groundCreateReference(DIRREF, tmpId));

    node->accessArg = groundCreateReference(VALREF, tmpId);

    groundAddInstructionToProgram(&gp, add);
    return Success(GroundProgram, charptr, gp);
}

static inline ResultType(GroundProgram, charptr) generateSubNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 2) {
        return Error(GroundProgram, charptr, "sub requires arguments");
    }

    // Use this function for type checking
    ResultType(SolsType, charptr) type = getNodeType(node, scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    GroundProgram gp = groundCreateProgram();
    GroundInstruction add = groundCreateInstruction(SUBTRACT);
    groundAddReferenceToInstruction(&add, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&add, node->children.at[1].accessArg);

    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for temporary identifier in subtract");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_SUB_%zu", scope->tmpCounter++);

    groundAddReferenceToInstruction(&add, groundCreateReference(DIRREF, tmpId));

    node->accessArg = groundCreateReference(VALREF, tmpId);

    groundAddInstructionToProgram(&gp, add);
    return Success(GroundProgram, charptr, gp);
}

static inline ResultType(GroundProgram, charptr) generateMulNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 2) {
        return Error(GroundProgram, charptr, "mul requires arguments");
    }

    // Use this function for type checking
    ResultType(SolsType, charptr) type = getNodeType(node, scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    GroundProgram gp = groundCreateProgram();
    GroundInstruction add = groundCreateInstruction(MULTIPLY);
    groundAddReferenceToInstruction(&add, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&add, node->children.at[1].accessArg);

    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for temporary identifier in multiply");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_MUL_%zu", scope->tmpCounter++);

    groundAddReferenceToInstruction(&add, groundCreateReference(DIRREF, tmpId));

    node->accessArg = groundCreateReference(VALREF, tmpId);

    groundAddInstructionToProgram(&gp, add);
    return Success(GroundProgram, charptr, gp);
}

static inline ResultType(GroundProgram, charptr) generateDivNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 2) {
        return Error(GroundProgram, charptr, "div requires arguments");
    }

    // Use this function for type checking
    ResultType(SolsType, charptr) type = getNodeType(node, scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    GroundProgram gp = groundCreateProgram();
    GroundInstruction add = groundCreateInstruction(DIVIDE);
    groundAddReferenceToInstruction(&add, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&add, node->children.at[1].accessArg);

    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for temporary identifier in divide");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_DIV_%zu", scope->tmpCounter++);

    groundAddReferenceToInstruction(&add, groundCreateReference(DIRREF, tmpId));

    node->accessArg = groundCreateReference(VALREF, tmpId);

    groundAddInstructionToProgram(&gp, add);
    return Success(GroundProgram, charptr, gp);
}

static inline ResultType(GroundProgram, charptr) generateEqualNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 2) {
        return Error(GroundProgram, charptr, "equal requires arguments");
    }

    // Use this function for type checking
    ResultType(SolsType, charptr) type = getNodeType(node, scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    GroundProgram gp = groundCreateProgram();
    GroundInstruction add = groundCreateInstruction(EQUAL);
    groundAddReferenceToInstruction(&add, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&add, node->children.at[1].accessArg);

    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for temporary identifier in equal");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_EQUAL_%zu", scope->tmpCounter++);

    groundAddReferenceToInstruction(&add, groundCreateReference(DIRREF, tmpId));

    node->accessArg = groundCreateReference(VALREF, tmpId);

    groundAddInstructionToProgram(&gp, add);
    return Success(GroundProgram, charptr, gp);
}

static inline ResultType(GroundProgram, charptr) generateInequalNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 2) {
        return Error(GroundProgram, charptr, "inequal requires arguments");
    }

    // Use this function for type checking
    ResultType(SolsType, charptr) type = getNodeType(node, scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    GroundProgram gp = groundCreateProgram();
    GroundInstruction add = groundCreateInstruction(INEQUAL);
    groundAddReferenceToInstruction(&add, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&add, node->children.at[1].accessArg);

    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for temporary identifier in inequal");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_INEQUAL_%zu", scope->tmpCounter++);

    groundAddReferenceToInstruction(&add, groundCreateReference(DIRREF, tmpId));

    node->accessArg = groundCreateReference(VALREF, tmpId);

    groundAddInstructionToProgram(&gp, add);
    return Success(GroundProgram, charptr, gp);
}

static inline ResultType(GroundProgram, charptr) generateGreaterNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 2) {
        return Error(GroundProgram, charptr, "greater requires arguments");
    }

    // Use this function for type checking
    ResultType(SolsType, charptr) type = getNodeType(node, scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    GroundProgram gp = groundCreateProgram();
    GroundInstruction add = groundCreateInstruction(GREATER);
    groundAddReferenceToInstruction(&add, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&add, node->children.at[1].accessArg);

    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for temporary identifier in greater");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_GREATER_%zu", scope->tmpCounter++);

    groundAddReferenceToInstruction(&add, groundCreateReference(DIRREF, tmpId));

    node->accessArg = groundCreateReference(VALREF, tmpId);

    groundAddInstructionToProgram(&gp, add);
    return Success(GroundProgram, charptr, gp);
}

static inline ResultType(GroundProgram, charptr) generateEqGreaterNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 2) {
        return Error(GroundProgram, charptr, "eqgreater requires arguments");
    }

    // Use this function for type checking
    ResultType(SolsType, charptr) type = getNodeType(node, scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    GroundProgram gp = groundCreateProgram();
    GroundInstruction add = groundCreateInstruction(LESSER);
    groundAddReferenceToInstruction(&add, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&add, node->children.at[1].accessArg);

    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for temporary identifier in eqgreater");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_EQGREATER_%zu", scope->tmpCounter++);

    groundAddReferenceToInstruction(&add, groundCreateReference(DIRREF, tmpId));

    node->accessArg = groundCreateReference(VALREF, tmpId);

    groundAddInstructionToProgram(&gp, add);

    GroundInstruction not = groundCreateInstruction(NOT);
    groundAddReferenceToInstruction(&not, groundCreateReference(VALREF, tmpId));
    groundAddReferenceToInstruction(&not, groundCreateReference(DIRREF, tmpId));

    groundAddInstructionToProgram(&gp, not);

    return Success(GroundProgram, charptr, gp);
}

static inline ResultType(GroundProgram, charptr) generateLesserNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 2) {
        return Error(GroundProgram, charptr, "lesser requires arguments");
    }

    // Use this function for type checking
    ResultType(SolsType, charptr) type = getNodeType(node, scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    GroundProgram gp = groundCreateProgram();
    GroundInstruction add = groundCreateInstruction(LESSER);
    groundAddReferenceToInstruction(&add, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&add, node->children.at[1].accessArg);

    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for temporary identifier in lesser");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_LESSER_%zu", scope->tmpCounter++);

    groundAddReferenceToInstruction(&add, groundCreateReference(DIRREF, tmpId));

    node->accessArg = groundCreateReference(VALREF, tmpId);

    groundAddInstructionToProgram(&gp, add);
    return Success(GroundProgram, charptr, gp);
}

static inline ResultType(GroundProgram, charptr) generateEqLesserNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 2) {
        return Error(GroundProgram, charptr, "eqlesser requires arguments");
    }

    // Use this function for type checking
    ResultType(SolsType, charptr) type = getNodeType(node, scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    GroundProgram gp = groundCreateProgram();
    GroundInstruction add = groundCreateInstruction(GREATER);
    groundAddReferenceToInstruction(&add, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&add, node->children.at[1].accessArg);

    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for temporary identifier in eqlesser");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_LESSER_%zu", scope->tmpCounter++);

    groundAddReferenceToInstruction(&add, groundCreateReference(DIRREF, tmpId));

    node->accessArg = groundCreateReference(VALREF, tmpId);

    groundAddInstructionToProgram(&gp, add);

    GroundInstruction not = groundCreateInstruction(NOT);
    groundAddReferenceToInstruction(&not, groundCreateReference(VALREF, tmpId));
    groundAddReferenceToInstruction(&not, groundCreateReference(DIRREF, tmpId));

    groundAddInstructionToProgram(&gp, not);

    return Success(GroundProgram, charptr, gp);
}

ResultType(GroundProgram, charptr) generateCodeBlockNode(SolsNode* node, SolsScope* scope) {
    // Nothing needs to be done, as children are handled by the generateCode function
    (void)node; (void)scope;
    return Success(GroundProgram, charptr, groundCreateProgram());
}

ResultType(GroundProgram, charptr) generateExprInParenNode(SolsNode* node, SolsScope* scope) {
    // All that needs to be done is to return the child's return id
    node->accessArg = node->children.at[node->children.count - 1].accessArg;
    (void)scope;
    return Success(GroundProgram, charptr, groundCreateProgram());
}

static inline ResultType(GroundProgram, charptr) generateWhileNode(SolsNode* node, SolsScope* scope) {
    GroundProgram gp = groundCreateProgram();

    char* start_label = malloc(64);
    snprintf(start_label, 64, "__SOLS_WHILE_START_%zu", scope->tmpCounter++);

    char* end_label = malloc(64);
    snprintf(end_label, 64, "__SOLS_WHILE_END_%zu", scope->tmpCounter++);

    GroundInstruction start_label_inst = groundCreateInstruction(CREATELABEL);
    groundAddReferenceToInstruction(&start_label_inst, groundCreateReference(LABEL, start_label));
    groundAddInstructionToProgram(&gp, start_label_inst);

    ResultType(GroundProgram, charptr) cond_code = generateCode(&node->children.at[0], scope);
    if (cond_code.error) return cond_code;
    for (size_t i = 0; i < cond_code.as.success.size; i++) {
        groundAddInstructionToProgram(&gp, cond_code.as.success.instructions[i]);
    }

    ResultType(SolsType, charptr) type = getNodeType(&node->children.at[0], scope);
    if (type.error) return Error(GroundProgram, charptr, type.as.error);
    if (type.as.success.type != STT_BOOL) {
        return Error(GroundProgram, charptr, "While condition must be a boolean");
    }

    char* tmp_inverted_cond = malloc(64);
    snprintf(tmp_inverted_cond, 64, "__SOLS_IF_COND_NOT_%zu", scope->tmpCounter++);
    GroundInstruction not_inst = groundCreateInstruction(NOT);
    groundAddReferenceToInstruction(&not_inst, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&not_inst, groundCreateReference(DIRREF, tmp_inverted_cond));
    groundAddInstructionToProgram(&gp, not_inst);

    GroundInstruction if_inst = groundCreateInstruction(IF);
    groundAddReferenceToInstruction(&if_inst, groundCreateReference(VALREF, tmp_inverted_cond));
    groundAddReferenceToInstruction(&if_inst, groundCreateReference(LINEREF, end_label));
    groundAddInstructionToProgram(&gp, if_inst);

    ResultType(GroundProgram, charptr) body_code = generateCode(&node->children.at[1], scope);
    if (body_code.error) return body_code;
    for (size_t i = 0; i < body_code.as.success.size; i++) {
        groundAddInstructionToProgram(&gp, body_code.as.success.instructions[i]);
    }

    GroundInstruction jump_inst = groundCreateInstruction(JUMP);
    groundAddReferenceToInstruction(&jump_inst, groundCreateReference(LINEREF, start_label));
    groundAddInstructionToProgram(&gp, jump_inst);

    GroundInstruction end_label_inst = groundCreateInstruction(CREATELABEL);
    groundAddReferenceToInstruction(&end_label_inst, groundCreateReference(LABEL, end_label));
    groundAddInstructionToProgram(&gp, end_label_inst);

    return Success(GroundProgram, charptr, gp);
}

ResultType(GroundProgram, charptr) generateIfNode(SolsNode* node, SolsScope* scope);
ResultType(GroundProgram, charptr) generateIfNode(SolsNode* node, SolsScope* scope) {
    GroundProgram gp = groundCreateProgram();

    ResultType(GroundProgram, charptr) cond_code = generateCode(&node->children.at[0], scope);
    if (cond_code.error) return cond_code;
    for (size_t i = 0; i < cond_code.as.success.size; i++) {
        groundAddInstructionToProgram(&gp, cond_code.as.success.instructions[i]);
    }

    ResultType(SolsType, charptr) type = getNodeType(&node->children.at[0], scope);
    if (type.error) return Error(GroundProgram, charptr, type.as.error);
    if (type.as.success.type != STT_BOOL) {
        return Error(GroundProgram, charptr, "If condition must be a boolean");
    }

    char* end_label = malloc(64);
    snprintf(end_label, 64, "__SOLS_IF_END_%zu", scope->tmpCounter++);

    char* final_label = malloc(64);
    snprintf(final_label, 64, "__SOLS_IF_END_%zu", scope->tmpCounter++);

    char* tmp_inverted_cond = malloc(64);
    snprintf(tmp_inverted_cond, 64, "__SOLS_IF_COND_NOT_%zu", scope->tmpCounter++);
    GroundInstruction not_inst = groundCreateInstruction(NOT);
    groundAddReferenceToInstruction(&not_inst, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&not_inst, groundCreateReference(DIRREF, tmp_inverted_cond));
    groundAddInstructionToProgram(&gp, not_inst);

    GroundInstruction if_inst = groundCreateInstruction(IF);
    groundAddReferenceToInstruction(&if_inst, groundCreateReference(VALREF, tmp_inverted_cond));
    groundAddReferenceToInstruction(&if_inst, groundCreateReference(LINEREF, end_label));
    groundAddInstructionToProgram(&gp, if_inst);

    ResultType(GroundProgram, charptr) body_code = generateCode(&node->children.at[1], scope);
    if (body_code.error) return body_code;
    for (size_t i = 0; i < body_code.as.success.size; i++) {
        groundAddInstructionToProgram(&gp, body_code.as.success.instructions[i]);
    }

    GroundInstruction toEnd = groundCreateInstruction(JUMP);
    groundAddReferenceToInstruction(&toEnd, groundCreateReference(LINEREF, final_label));
    groundAddInstructionToProgram(&gp, toEnd);

    GroundInstruction label_inst = groundCreateInstruction(CREATELABEL);
    groundAddReferenceToInstruction(&label_inst, groundCreateReference(LABEL, end_label));
    groundAddInstructionToProgram(&gp, label_inst);

    if (node->children.count >= 2) {
        // Handle else
        for (size_t i = 2; i < node->children.count; i++) {
            SolsNode* elseNode = &node->children.at[i];
            if (elseNode->children.at[0].type == SNT_IF) {
                ResultType(GroundProgram, charptr) ifCode = generateIfNode(&elseNode->children.at[0], scope);
                if (ifCode.error) {
                    return ifCode;
                }
                // Don't insert the last instruction
                for (size_t j = 0; j < ifCode.as.success.size - 1; j++) {
                    groundAddInstructionToProgram(&gp, ifCode.as.success.instructions[j]);
                }
                // Insert our instruction to go to the end if the condition is true
                groundAddInstructionToProgram(&gp, toEnd);

                // Now insert the last instruction
                groundAddInstructionToProgram(&gp, ifCode.as.success.instructions[ifCode.as.success.size - 1]);

            } else if (elseNode->children.at[0].type == SNT_CODE_BLOCK) {
                ResultType(GroundProgram, charptr) elseCode = generateCode(&elseNode->children.at[0], scope);
                if (elseCode.error) {
                    return elseCode;
                }
                for (size_t j = 0; j < elseCode.as.success.size; j++) {
                    groundAddInstructionToProgram(&gp, elseCode.as.success.instructions[j]);
                }
            }
        }
    }

    label_inst = groundCreateInstruction(CREATELABEL);
    groundAddReferenceToInstruction(&label_inst, groundCreateReference(LABEL, final_label));
    groundAddInstructionToProgram(&gp, label_inst);


    return Success(GroundProgram, charptr, gp);
}

ResultType(GroundProgram, charptr) generateLambdaNode(SolsNode* node, SolsScope* scope) {
    GroundProgram gp = groundCreateProgram();

    // Generate function signature
    GroundInstruction signature = groundCreateInstruction(FUN);
    char* lambdaId = malloc(sizeof(char) * 64);
    snprintf(lambdaId, 64, "__SOLS_LAMBDA_%zu", scope->tmpCounter++);

    node->accessArg = groundCreateReference(VALREF, lambdaId);

    groundAddReferenceToInstruction(&signature, groundCreateReference(FNREF, lambdaId));
    ResultType(GroundArg, charptr) arg = createGroundArgFromSolsType(node->as.type.returnType, scope);
    if (arg.error) {
        return Error(GroundProgram, charptr, arg.as.error);
    }
    groundAddReferenceToInstruction(&signature, arg.as.success);
    for (size_t i = 0; i < node->as.type.children.count; i++) {
        // Add type
        ResultType(GroundArg, charptr) arg = createGroundArgFromSolsType(&node->as.type.children.at[i].type, scope);
        if (arg.error) {
            return Error(GroundProgram, charptr, arg.as.error);
        }
        groundAddReferenceToInstruction(&signature, arg.as.success);

        // Add arg name
        groundAddReferenceToInstruction(&signature, groundCreateReference(DIRREF, node->as.type.children.at[i].name));
    }

    groundAddInstructionToProgram(&gp, signature);

    // Create a scope for lambda arguments
    SolsScope lambdaScope = copySolsScope(scope);
    // Set the scope's return type
    lambdaScope.returnType = *node->as.type.returnType;

    for (size_t i = 0; i < node->as.type.children.count; i++) {
        ResultType(SolsType, charptr) resolvedType = resolveValueType(&node->as.type.children.at[i].type, scope);
        if (resolvedType.error) {
            return Error(GroundProgram, charptr, resolvedType.as.error);
        }
        addVariableToScope(&lambdaScope, node->as.type.children.at[i].name, resolvedType.as.success);
    }

    // Generate children and add then to this program
    ResultType(GroundProgram, charptr) bodyCode = generateCode(&node->children.at[0], &lambdaScope);
    if (bodyCode.error) return bodyCode;
    for (size_t i = 0; i < bodyCode.as.success.size; i++) {
        groundAddInstructionToProgram(&gp, bodyCode.as.success.instructions[i]);
    }

    // End the function
    groundAddInstructionToProgram(&gp, groundCreateInstruction(ENDFUN));

    return Success(GroundProgram, charptr, gp);
}

ResultType(GroundProgram, charptr) generateDefNode(SolsNode* node, SolsScope* scope) {
    GroundProgram gp = groundCreateProgram();

    // Register the function in the current scope so calls can resolve it
    // node->children.at[0] is the identifier node for the function name
    if (node->children.count < 2 || node->children.at[0].type != SNT_IDENTIFIER) {
        return Error(GroundProgram, charptr, "Invalid def node shape (expected name + body)");
    }

    char* fnName = node->children.at[0].as.idName;
    SolsVariable* existing = findSolsVariable(scope, fnName);
    if (existing == NULL) {
        addVariableToScope(scope, fnName, node->as.type);
    } else {
        if (existing->typeinfo.type != STT_FUN) {
            return Error(GroundProgram, charptr, "A non-function variable already exists with this name");
        }
        if (compareTypes(&existing->typeinfo, &node->as.type) == false) {
            return Error(GroundProgram, charptr, "Function already exists with a different type signature");
        }
    }

    // Generate function signature
    GroundInstruction signature = groundCreateInstruction(FUN);

    node->accessArg = groundCreateReference(VALREF, fnName);

    groundAddReferenceToInstruction(&signature, groundCreateReference(FNREF, fnName));
    ResultType(SolsType, charptr) resolvedReturnType = resolveValueType(node->as.type.returnType, scope);
    if (resolvedReturnType.error) {
        return Error(GroundProgram, charptr, resolvedReturnType.as.error);
    }
    ResultType(GroundArg, charptr) arg = createGroundArgFromSolsType(&resolvedReturnType.as.success, scope);
    if (arg.error) {
        return Error(GroundProgram, charptr, arg.as.error);
    }
    groundAddReferenceToInstruction(&signature, arg.as.success);
    for (size_t i = 0; i < node->as.type.children.count; i++) {
        // Add type
        ResultType(GroundArg, charptr) arg = createGroundArgFromSolsType(&node->as.type.children.at[i].type, scope);
        if (arg.error) {
            return Error(GroundProgram, charptr, arg.as.error);
        }
        groundAddReferenceToInstruction(&signature, arg.as.success);

        // Add arg name
        groundAddReferenceToInstruction(&signature, groundCreateReference(DIRREF, node->as.type.children.at[i].name));
    }

    groundAddInstructionToProgram(&gp, signature);

    // Create a scope for function arguments
    SolsScope functionScope = copySolsScope(scope);

    // Set the scope's return type
    functionScope.returnType = resolvedReturnType.as.success;

    for (size_t i = 0; i < node->as.type.children.count; i++) {
        ResultType(SolsType, charptr) resolvedType = resolveValueType(&node->as.type.children.at[i].type, scope);
        if (resolvedType.error) {
            return Error(GroundProgram, charptr, resolvedType.as.error);
        }
        addVariableToScope(&functionScope, node->as.type.children.at[i].name, resolvedType.as.success);
    }

    // Generate children and add then to this program
    ResultType(GroundProgram, charptr) bodyCode = generateCode(&node->children.at[1], &functionScope);
    if (bodyCode.error) return bodyCode;
    for (size_t i = 0; i < bodyCode.as.success.size; i++) {
        groundAddInstructionToProgram(&gp, bodyCode.as.success.instructions[i]);
    }

    // End the function
    groundAddInstructionToProgram(&gp, groundCreateInstruction(ENDFUN));

    return Success(GroundProgram, charptr, gp);
}

ResultType(GroundProgram, charptr) generateFunctionCallNode(SolsNode* node, SolsScope* scope) {

    // Check whether the function exists and is callable
    ResultType(SolsType, charptr) type = getNodeType(&node->children.at[0], scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    char* oldId = NULL;

    if (type.as.success.type == STT_TEMPLATE) {
        SolsType* constructor = NULL;
        for (size_t i = 0; i < type.as.success.children.count; i++) {
            if (strcmp(type.as.success.children.at[i].name, "constructor") == 0) {
                constructor = &type.as.success.children.at[i].type;
                break;
            }
        }
        if (constructor == NULL) {
            return Error(GroundProgram, charptr, "Template type does not have a constructor");
        }
        type.as.success = *constructor;

        if (node->children.at[0].type == SNT_IDENTIFIER) {
            oldId = node->children.at[0].as.idName;
            Estr idName = CREATE_ESTR(node->children.at[0].as.idName);
            APPEND_ESTR(idName, "_SOLS_CONSTRUCTOR");
            node->children.at[0].as.idName = idName.str;
            node->children.at[0].accessArg = groundCreateReference(FNREF, idName.str);
        } else if (node->children.at[0].type == SNT_GENERIC_INIT) {
            Estr idName = CREATE_ESTR(node->children.at[0].accessArg.value.refName);
            APPEND_ESTR(idName, "_SOLS_CONSTRUCTOR");
            node->children.at[0].as.idName = idName.str;
            node->children.at[0].accessArg = groundCreateReference(FNREF, idName.str);
            node->children.at[0].type = SNT_IDENTIFIER;
        }

    }

    size_t argCount = node->children.count - 1;

    // Ensure the argument types match the function types
    if (node->children.count - 1 != type.as.success.children.count) {
        return Error(GroundProgram, charptr, "Incorrect amount of arguments for function");
    }

    for (size_t i = 1; i < node->children.count; i++) {
        ResultType(SolsType, charptr) argtype = getNodeType(&node->children.at[i], scope);
        if (argtype.error) {
            return Error(GroundProgram, charptr, argtype.as.error);
        }

        size_t paramIdx = i - 1;
        if (paramIdx < type.as.success.children.count) {
            if (type.as.success.children.at[paramIdx].type.type == STT_UNKNOWN) {
                ResultType(SolsType, charptr) resolvedType = resolveValueType(&type.as.success.children.at[paramIdx].type, scope);
                if (resolvedType.error) {
                    return Error(GroundProgram, charptr, resolvedType.as.error);
                }
                type.as.success.children.at[paramIdx].type = resolvedType.as.success;
            }
            if (compareTypes(&argtype.as.success, &type.as.success.children.at[paramIdx].type) == false) {
                return Error(GroundProgram, charptr, "Types incorrect for function call");
            }
        }
    }


    // Now that everything seems to be fine, call the function
    GroundInstruction gi;

    // If we're calling a method, use the instruction for that
    if (node->children.at[0].type == SNT_DOT) {
        gi = groundCreateInstruction(CALLMETHOD);
        List(charptr) list = newList(charptr);
        // Go down the tree to find all identifiers
        SolsNode* currentNode = &node->children.at[0];
        for (;;) {
            if (currentNode->type == SNT_DOT) {
                append(list, currentNode->children.at[1].as.idName);
                currentNode = &currentNode->children.at[0];
            } else {
                groundAddReferenceToInstruction(&gi, groundCreateReference(DIRREF, currentNode->as.idName));
                for (size_t i = list.count - 1; i > 0; i--) {
                    groundAddReferenceToInstruction(&gi, groundCreateReference(DIRREF, *get(list, i)));
                }
                break;
            }
        }
        groundAddReferenceToInstruction(&gi, groundCreateReference(FNREF, node->children.at[0].children.at[1].as.idName));
    } else {
        gi = groundCreateInstruction(CALL);
        groundAddReferenceToInstruction(&gi, groundCreateReference(FNREF, node->children.at[0].accessArg.value.refName));
    }

    for (size_t i = 1; i < node->children.count; i++) {
        groundAddReferenceToInstruction(&gi, node->children.at[i].accessArg);
    }

    char* returnStr = malloc(sizeof(char) * 64);
    if (returnStr == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for tmp identifier");
    }
    snprintf(returnStr, 64, "__SOLS_TMP_CALL_%zu", scope->tmpCounter++);

    groundAddReferenceToInstruction(&gi, groundCreateReference(DIRREF, returnStr));

    GroundProgram program = groundCreateProgram();
    groundAddInstructionToProgram(&program, gi);

    node->accessArg = groundCreateReference(VALREF, returnStr);

    if (oldId != NULL) {
        node->children.at[0].as.idName = oldId;
    }

    return Success(GroundProgram, charptr, program);

}

ResultType(GroundProgram, charptr) generateReturnNode(SolsNode* node, SolsScope* scope) {
    if (node->children.count < 1) {
        return Error(GroundProgram, charptr, "Expecting a value in return");
    }

    ResultType(SolsType, charptr) type = getNodeType(&node->children.at[0], scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    if (scope->returnType.type == STT_UNKNOWN) {
        scope->returnType = type.as.success;
        ResultType(SolsType, charptr) resolvedType = resolveValueType(&node->children.at[0].as.type, scope);
        if (resolvedType.error) {
            return Error(GroundProgram, charptr, resolvedType.as.error);
        }
        scope->returnType = resolvedType.as.success;
    }

    if (scope->returnType.type == STT_GENERIC && scope->returnType.genericChildren.count > 0 && scope->returnType.identifierType != NULL) {
        Estr mangledName = CREATE_ESTR(scope->returnType.identifierType);
        APPEND_ESTR(mangledName, "_SOLS_GENERIC_");
        bool mangledOk = true;
        for (size_t i = 0; i < scope->returnType.genericChildren.count && mangledOk; i++) {
            ResultType(GroundArg, charptr) arg = createGroundArgFromSolsType(&scope->returnType.genericChildren.at[i], scope);
            if (arg.error) {
                mangledOk = false;
            } else {
                APPEND_ESTR(mangledName, arg.as.success.value.refName);
                APPEND_ESTR(mangledName, "_");
            }
        }
        if (mangledOk) {
            SolsVariable* var = findSolsVariable(scope, mangledName.str);
            if (var != NULL) {
                SolsType* constructor = NULL;
                for (size_t i = 0; i < var->typeinfo.children.count; i++) {
                    if (strcmp(var->typeinfo.children.at[i].name, "constructor") == 0) {
                        constructor = &var->typeinfo.children.at[i].type;
                        break;
                    }
                }
                if (constructor != NULL && constructor->returnType != NULL) {
                    scope->returnType = *constructor->returnType;
                }
            }
        }
    }

    if (compareTypes(&type.as.success, &scope->returnType) == false) {
        return Error(GroundProgram, charptr, "Mismatched return type");
    }

    GroundProgram program = groundCreateProgram();
    GroundInstruction inst = groundCreateInstruction(RETURN);

    groundAddReferenceToInstruction(&inst, node->children.at[0].accessArg);

    groundAddInstructionToProgram(&program, inst);

    return Success(GroundProgram, charptr, program);
}

// For generateUseNode function, implemented in src/main.c
char* getFileContents(const char* filename);

ResultType(GroundProgram, charptr) generateUseNode(SolsNode* node, SolsScope* scope) {
    char* libraryName = node->as.idName;
    char* libPath = getenv("SOLSTICE_LIBS");
    if (libPath == NULL) {
        libPath = "/usr/lib/solstice";
    }

    Estr filePath = CREATE_ESTR(libPath);
    APPEND_ESTR(filePath, "/");
    APPEND_ESTR(filePath, libraryName);
    APPEND_ESTR(filePath, ".sols");

    // Steal the main function for use here
    char* file = getFileContents(filePath.str);
    if (file == NULL) {
        return Error(GroundProgram, charptr, "Couldn't read contents of imported file");
    }
    ResultType(SolsLexer, charptr) lexer = createLexer(file);
    if (lexer.error) {
        printf("While lexing file %s:\n", filePath.str);
        printf("Error while creating lexer: %s", lexer.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }
    ResultType(Nothing, charptr) lexed = lex(&lexer.as.success);
    if (lexed.error) {
        printf("While lexing file %s:\n", filePath.str);
        printf("%s\n", lexed.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }

    // Detect and parse types
    ResultType(SolsTokens, charptr) typed = addTypeInfo(&lexer.as.success.output);
    if (typed.error) {
        printf("While parsing types in file %s:\n", filePath.str);
        printf("%s\n", typed.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }

    // Parse file
    ResultType(SolsParser, charptr) parser = createSolsParser(&typed.as.success);
    if (parser.error) {
        printf("While parsing file %s:\n", filePath.str);
        printf("Error while creating parser: %s\n", parser.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }
    ResultType(Nothing, charptr) parsed = parse(&parser.as.success);
    if (parsed.error) {
        printf("While parsing file %s:\n", filePath.str);
        printf("%s\n", parsed.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }

    SolsScope newScope = {
        .variables = NULL,
        .tmpCounter = 0,
        .returnType = createSolsType(STT_INT).as.success
    };

    // Do codegen on root node
    ResultType(GroundProgram, charptr) codegen = generateCode(&parser.as.success.output, &newScope);
    if (codegen.error) {
        printf("While generating code for file %s:\n", filePath.str);
        printf("%s\n", codegen.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }

    // Insert all the stuff into our scope
    SolsVariable *var, *tmp;
    HASH_ITER(hh, newScope.variables, var, tmp) {
        addVariableToScope(scope, var->id, var->typeinfo);
    }

    return Success(GroundProgram, charptr, codegen.as.success);
}

ResultType(GroundProgram, charptr) generateInlineGroundNode(SolsNode* node, SolsScope* scope) {
    return Success(GroundProgram, charptr, groundParseFile(node->as.inlineGround));
}

ResultType(GroundProgram, charptr) generateLocalUseNode(SolsNode* node, SolsScope* scope) {
    char* libraryName = node->as.idName;

    Estr filePath = CREATE_ESTR("");

    if (fileDir == NULL) {
        APPEND_ESTR(filePath, "./");
    } else {
        APPEND_ESTR(filePath, fileDir);
        APPEND_ESTR(filePath, "/");
    }

    APPEND_ESTR(filePath, libraryName);
    APPEND_ESTR(filePath, ".sols");

    char* backup = fileDir;

#ifndef _WIN32
    {
        char tmp[FILENAME_MAX];
        char pwd[FILENAME_MAX];
        getcwd(pwd, sizeof(pwd));
        snprintf(tmp, FILENAME_MAX, "%s/%s", fileDir, libraryName);
        fileDir = dirname(tmp);
    }
#endif
// Steal the main function for use here
    char* file = getFileContents(filePath.str);
    if (file == NULL) {
        return Error(GroundProgram, charptr, "Couldn't read contents of imported file");
    }
    ResultType(SolsLexer, charptr) lexer = createLexer(file);
    if (lexer.error) {
        printf("While lexing file %s:\n", filePath.str);
        printf("Error while creating lexer: %s", lexer.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }
    ResultType(Nothing, charptr) lexed = lex(&lexer.as.success);
    if (lexed.error) {
        printf("While lexing file %s:\n", filePath.str);
        printf("%s\n", lexed.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }

    // Detect and parse types
    ResultType(SolsTokens, charptr) typed = addTypeInfo(&lexer.as.success.output);
    if (typed.error) {
        printf("While parsing types in file %s:\n", filePath.str);
        printf("%s\n", typed.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }

    // Parse file
    ResultType(SolsParser, charptr) parser = createSolsParser(&typed.as.success);
    if (parser.error) {
        printf("While parsing file %s:\n", filePath.str);
        printf("Error while creating parser: %s\n", parser.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }
    ResultType(Nothing, charptr) parsed = parse(&parser.as.success);
    if (parsed.error) {
        printf("While parsing file %s:\n", filePath.str);
        printf("%s\n", parsed.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }

    SolsScope newScope = {
        .variables = NULL,
        .tmpCounter = 0,
        .returnType = createSolsType(STT_INT).as.success
    };

    // Do codegen on root node
    ResultType(GroundProgram, charptr) codegen = generateCode(&parser.as.success.output, &newScope);
    if (codegen.error) {
        printf("While generating code for file %s:\n", filePath.str);
        printf("%s\n", codegen.as.error);
        return Error(GroundProgram, charptr, "Error with use");
    }

    // Insert all the stuff into our scope
    SolsVariable *var, *tmp;
    HASH_ITER(hh, newScope.variables, var, tmp) {
        addVariableToScope(scope, var->id, var->typeinfo);
    }

    fileDir = backup;

    return Success(GroundProgram, charptr, codegen.as.success);
}
ResultType(Nothing, charptr) markAsGenericField(SolsType* type, char* fieldName);
ResultType(Nothing, charptr) markAsGenericField(SolsType* type, char* fieldName) {
    if (type->identifierType != NULL && strcmp(type->identifierType, fieldName) == 0) {
        type->metadata.isGenericField = true;
    }
    for (size_t i = 0; i < type->children.count; i++) {
        markAsGenericField(&type->children.at[i].type, fieldName);
    }
    return Success(Nothing, charptr, {});
}

// Call this function when a generic struct is being defined
// This function generates no code, only enters a generic into the type system
ResultType(Nothing, charptr) handleGenericStructNode(SolsNode* node, SolsScope* scope) {
    SolsType genericType = ({
        ResultType(SolsType, charptr) _result = createSolsType(STT_TEMPLATE);
        if (_result.error) {
            return Error(Nothing, charptr, _result.as.error);
        }
        _result.as.success.metadata.isGenericStruct = true;
        _result.as.success.metadata.genericStructNode = node;
        _result.as.success;
    });

    SolsScope copyScope = copySolsScope(scope);

    // Fill the scope with filler types for generics
    for (size_t i = 0; i < node->children.at[0].children.count; i++) {
        ResultType(SolsType, charptr) type = createSolsType(STT_GENERIC);
        if (type.error) {
            return Error(Nothing, charptr, type.as.error);
        }
        type.as.success.identifierType = node->children.at[0].children.at[i].as.idName;
        addVariableToScope(&copyScope, node->children.at[0].children.at[i].as.idName, type.as.success);
    }

    // Generate the node type without doing codegen
    for (size_t i = 1; i < node->children.count; i++) {
        SolsNode* child = &node->children.at[i];

        bool private = false;
        bool protected = false;

        if (child->type == SNT_DEF_PRIVATE) {
            private = true;
            child->type = SNT_DEF;
        }
        if (child->type == SNT_SET_PRIVATE) {
            private = true;
            child->type = SNT_OP_SET;
        }
        if (child->type == SNT_DEF_PROTECTED) {
            protected = true;
            child->type = SNT_DEF;
        }
        if (child->type == SNT_SET_PROTECTED) {
            protected = true;
            child->type = SNT_OP_SET;
        }
        switch (child->type) {
            case SNT_OP_SET: {
                ResultType(SolsType, charptr) type = getNodeType(&child->children.at[1], &copyScope);
                if (type.error) {
                    return Error(Nothing, charptr, type.as.error);
                }
                type.as.success.metadata.isPrivate = private;
                type.as.success.metadata.isProtected = protected;
                addChildToSolsType(&genericType, type.as.success, child->children.at[0].as.idName);
                break;
            }
            case SNT_DEF: {
                ResultType(SolsType, charptr) childType = getNodeType(child, &copyScope);
                if (childType.error) {
                    return Error(Nothing, charptr, childType.as.error);
                }
                childType.as.success.metadata.isPrivate = private;
                childType.as.success.metadata.isProtected = protected;
                addChildToSolsType(&genericType, childType.as.success, child->children.at[0].as.idName);
                break;
            }
            case SNT_DESTRUCTOR: {
                ResultType(SolsType, charptr) childType = getNodeType(child, &copyScope);
                if (childType.error) {
                    return Error(Nothing, charptr, childType.as.error);
                }
                childType.as.success.metadata.isProtected = true;
                addChildToSolsType(&genericType, childType.as.success, "destructor");
                break;
            }
            case SNT_DUPLICATOR: {
                ResultType(SolsType, charptr) childType = getNodeType(child, &copyScope);
                if (childType.error) {
                    return Error(Nothing, charptr, childType.as.error);
                }
                childType.as.success.metadata.isProtected = true;
                addChildToSolsType(&genericType, childType.as.success, "duplicator");
                break;
            }
            case SNT_CONSTRUCTOR: {
                ResultType(SolsType, charptr) childType = getNodeType(child, &copyScope);
                if (childType.error) {
                    return Error(Nothing, charptr, childType.as.error);
                }
                childType.as.success.metadata.isPrivate = true;
                addChildToSolsType(&genericType, childType.as.success, "constructor");
                break;
            }
            case SNT_STRUCT_AS: {
                ResultType(SolsType, charptr) childType = getNodeType(child, &copyScope);
                if (childType.error) {
                    return Error(Nothing, charptr, childType.as.error);
                }
                Estr methodName = CREATE_ESTR("");
                SolsType* asType = &child->children.at[0].as.type;
                if (asType->identifierType != NULL) {
                    methodName = CREATE_ESTR(asType->identifierType);
                } else {
                    switch (asType->type) {
                        case STT_INT: methodName = CREATE_ESTR("int"); break;
                        case STT_STRING: methodName = CREATE_ESTR("string"); break;
                        case STT_DOUBLE: methodName = CREATE_ESTR("double"); break;
                        case STT_BOOL: methodName = CREATE_ESTR("bool"); break;
                        case STT_CHAR: methodName = CREATE_ESTR("char"); break;
                        default:
                            return Error(Nothing, charptr, "FIXME anonymous types not yet implemented in generic struct");
                    }
                }
                APPEND_ESTR(methodName, "_SOLS_AS");
                childType.as.success.metadata.isPrivate = private;
                childType.as.success.metadata.isProtected = protected;
                addChildToSolsType(&genericType, childType.as.success, methodName.str);
                break;
            }
        }
    }

    // Mark nested references to generic parameters so resolveValueType
    // short-circuits instead of trying to look them up in the scope.
    for (size_t i = 0; i < node->children.at[0].children.count; i++) {
        markAsGenericField(&genericType, node->children.at[0].children.at[i].as.idName);
    }

    addVariableToScope(scope, node->as.idName, genericType);
    return Success(Nothing, charptr, {});
}

ResultType(GroundProgram, charptr) generateStructNode(SolsNode* node, SolsScope* scope) {
    size_t startChild = 0;
    if (node->children.at[0].type == SNT_GENERIC) {
        if (node->children.at[0].children.count != 0) {
            ResultType(Nothing, charptr) res = handleGenericStructNode(node, scope);
            if (res.error) {
                return Error(GroundProgram, charptr, res.as.error);
            }
            return Success(GroundProgram, charptr, groundCreateProgram());
        } else {
            startChild = 1;
        }
    }
    SolsType type = ({
        ResultType(SolsType, charptr) type = createSolsType(STT_TEMPLATE);
        if (type.error) {
            return Error(GroundProgram, charptr, type.as.error);
        }
        type.as.success;
    });
    SolsNode* constructor = NULL;
    GroundProgram constants = groundCreateProgram();
    GroundProgram structDef = groundCreateProgram();
    GroundInstruction structDefInst = groundCreateInstruction(STRUCT);
    groundAddReferenceToInstruction(&structDefInst, groundCreateReference(TYPEREF, node->as.idName));
    groundAddInstructionToProgram(&structDef, structDefInst);
    for (size_t i = startChild; i < node->children.count; i++) {
        bool private = false;
        bool protected = false;
        // Add to type for type system
        SolsNode* child = &node->children.at[i];

        if (child->type == SNT_DEF_PRIVATE) {
            private = true;
            child->type = SNT_DEF;
        }
        if (child->type == SNT_SET_PRIVATE) {
            private = true;
            child->type = SNT_OP_SET;
        }
        if (child->type == SNT_DEF_PROTECTED) {
            protected = true;
            child->type = SNT_DEF;
        }
        if (child->type == SNT_SET_PROTECTED) {
            protected = true;
            child->type = SNT_OP_SET;
        }

        if (child->type == SNT_DEF) {
            ResultType(SolsType, charptr) childType = getNodeType(child, scope);
            if (childType.error) {
                return Error(GroundProgram, charptr, childType.as.error);
            }

            childType.as.success.metadata.isPrivate = private;
            childType.as.success.metadata.isProtected = protected;

            addChildToSolsType(&type, childType.as.success, child->children.at[0].as.idName);

            // Add struct members to new scope
            SolsScope childScope = copySolsScope(scope);

            SolsType selfType = ({
                ResultType(SolsType, charptr) _result = copySolsType(&type);
                if (_result.error) {
                    return Error(GroundProgram, charptr, _result.as.error);
                }
                _result.as.success;
            });
            selfType.type = STT_OBJECT;
            selfType.metadata.isProtected = true;

            addVariableToScope(&childScope, "self", selfType);

            // Generate the def node and add to struct
            ResultType(GroundProgram, charptr) defNode = generateDefNode(child, &childScope);
            if (defNode.error) {
                return Error(GroundProgram, charptr, defNode.as.error);
            }

            for (size_t j = 0; j < defNode.as.success.size; j++) {
                groundAddInstructionToProgram(&structDef, defNode.as.success.instructions[j]);
            }

            continue;
        } else if (child->type == SNT_CONSTRUCTOR) {
            constructor = child;
            continue;
        } else if (child->type == SNT_DESTRUCTOR) {
            GroundInstruction destructorInst = groundCreateInstruction(FUN);
            groundAddReferenceToInstruction(&destructorInst, groundCreateReference(FNREF, "destructor"));
            groundAddReferenceToInstruction(&destructorInst, groundCreateReference(TYPEREF, "any"));
            groundAddInstructionToProgram(&structDef, destructorInst);

            SolsScope childScope = copySolsScope(scope);

            SolsType selfType = ({
                ResultType(SolsType, charptr) _result = copySolsType(&type);
                if (_result.error) {
                    return Error(GroundProgram, charptr, _result.as.error);
                }
                _result.as.success;
            });
            selfType.type = STT_OBJECT;

            addVariableToScope(&childScope, "self", selfType);

            ResultType(GroundProgram, charptr) bodyCode = generateCode(child, &childScope);
            if (bodyCode.error) return bodyCode;
            for (size_t j = 0; j < bodyCode.as.success.size; j++) {
                groundAddInstructionToProgram(&structDef, bodyCode.as.success.instructions[j]);
            }
            groundAddInstructionToProgram(&structDef, groundCreateInstruction(ENDFUN));
            continue;
        } else if (child->type == SNT_DUPLICATOR) {
            GroundInstruction destructorInst = groundCreateInstruction(FUN);
            groundAddReferenceToInstruction(&destructorInst, groundCreateReference(FNREF, "duplicator"));
            groundAddReferenceToInstruction(&destructorInst, groundCreateReference(TYPEREF, "any"));
            groundAddReferenceToInstruction(&destructorInst, groundCreateReference(TYPEREF, "any"));
            groundAddReferenceToInstruction(&destructorInst, groundCreateReference(DIRREF, "old"));
            groundAddInstructionToProgram(&structDef, destructorInst);

            SolsScope childScope = copySolsScope(scope);

            SolsType selfType = ({
                ResultType(SolsType, charptr) _result = copySolsType(&type);
                if (_result.error) {
                    return Error(GroundProgram, charptr, _result.as.error);
                }
                _result.as.success;
            });
            selfType.type = STT_OBJECT;
            selfType.metadata.isProtected = true;

            addVariableToScope(&childScope, "self", selfType);

            // Also add one as the old type
            addVariableToScope(&childScope, "old", selfType);

            ResultType(GroundProgram, charptr) bodyCode = generateCode(child, &childScope);
            if (bodyCode.error) return bodyCode;
            for (size_t j = 0; j < bodyCode.as.success.size; j++) {
                groundAddInstructionToProgram(&structDef, bodyCode.as.success.instructions[j]);
            }
            GroundInstruction returnInst = groundCreateInstruction(RETURN);
            groundAddReferenceToInstruction(&returnInst, groundCreateReference(VALREF, "self"));
            groundAddInstructionToProgram(&structDef, returnInst);
            groundAddInstructionToProgram(&structDef, groundCreateInstruction(ENDFUN));
            continue;
        } else if (child->type == SNT_STRUCT_AS) {
            Estr methodName = CREATE_ESTR("");
            SolsType* asType = &child->children.at[0].as.type;
            if (asType->identifierType != NULL) {
                methodName = CREATE_ESTR(asType->identifierType);
            } else {
                switch (asType->type) {
                    case STT_INT:
                        methodName = CREATE_ESTR("int");
                        break;
                    case STT_STRING:
                        methodName = CREATE_ESTR("string");
                        break;
                    case STT_DOUBLE:
                        methodName = CREATE_ESTR("double");
                        break;
                    case STT_BOOL:
                        methodName = CREATE_ESTR("bool");
                        break;
                    case STT_CHAR:
                        methodName = CREATE_ESTR("char");
                        break;
                    case STT_FUN:
                    case STT_TEMPLATE:
                    case STT_OBJECT:
                    case STT_UNKNOWN:
                    case STT_NONE:
                        // FIXME handle anonymous stuff later
                        return Error(GroundProgram, charptr, "FIXME anonymous types are not yet implemented");
                        break;
                }
            }

            APPEND_ESTR(methodName, "_SOLS_AS");

            ResultType(SolsType, charptr) resolved = resolveValueType(child->as.type.returnType, scope);
            if (resolved.error) {
                return Error(GroundProgram, charptr, resolved.as.error);
            }
            *child->as.type.returnType = resolved.as.success;

            GroundInstruction asInst = groundCreateInstruction(FUN);
            groundAddReferenceToInstruction(&asInst, groundCreateReference(FNREF, methodName.str));
            groundAddReferenceToInstruction(&asInst, ({
                ResultType(GroundArg, charptr) _result = createGroundArgFromSolsType(asType, scope);
                if (_result.error) {
                    return Error(GroundProgram, charptr, _result.as.error);
                }
                _result.as.success;
            }));
            groundAddInstructionToProgram(&structDef, asInst);

            SolsScope childScope = copySolsScope(scope);
            SolsType selfType = ({
                ResultType(SolsType, charptr) _result = copySolsType(&type);
                if (_result.error) {
                    return Error(GroundProgram, charptr, _result.as.error);
                }
                _result.as.success;
            });
            selfType.type = STT_OBJECT;
            selfType.metadata.isProtected = true;

            addVariableToScope(&childScope, "self", selfType);

            childScope.returnType = *asType;
            ResultType(GroundProgram, charptr) bodyCode = generateCode(child, &childScope);
            if (bodyCode.error) return bodyCode;
            for (size_t j = 0; j < bodyCode.as.success.size; j++) {
                groundAddInstructionToProgram(&structDef, bodyCode.as.success.instructions[j]);
            }

            groundAddInstructionToProgram(&structDef, groundCreateInstruction(ENDFUN));

            child->as.type.metadata.isProtected = true;

            addChildToSolsType(&type, child->as.type, methodName.str);
            continue;
        }
        ResultType(SolsType, charptr) childType = getNodeType(&child->children.at[1], scope);
        if (childType.error) {
            return Error(GroundProgram, charptr, childType.as.error);
        }
        childType.as.success.metadata.isPrivate = private;
        childType.as.success.metadata.isProtected = protected;
        addChildToSolsType(&type, childType.as.success, child->children.at[0].as.idName);

        // Generate constant initial value
        ResultType(GroundProgram, charptr) childCode = generateCode(&child->children.at[1], scope);
        if (childCode.error) {
            return Error(GroundProgram, charptr, childCode.as.error);
        }
        for (size_t j = 0; j < childCode.as.success.size; j++) {
            groundAddInstructionToProgram(&constants, childCode.as.success.instructions[j]);
        }

        // Add to struct
        GroundInstruction structInst = groundCreateInstruction(SET);
        groundAddReferenceToInstruction(&structInst, groundCreateReference(DIRREF, child->children.at[0].as.idName));
        groundAddReferenceToInstruction(&structInst, child->children.at[1].accessArg);
        groundAddInstructionToProgram(&structDef, structInst);
    }
    groundAddInstructionToProgram(&structDef, groundCreateInstruction(ENDSTRUCT));

    // Construct constructor
    if (constructor != NULL) {
        GroundInstruction constructorInst = groundCreateInstruction(FUN);
        Estr constructorName = CREATE_ESTR(node->as.idName);
        APPEND_ESTR(constructorName, "_SOLS_CONSTRUCTOR");
        groundAddReferenceToInstruction(&constructorInst, groundCreateReference(FNREF, constructorName.str));
        groundAddReferenceToInstruction(&constructorInst, groundCreateReference(TYPEREF, node->as.idName));
        for (size_t i = 0; i < constructor->as.type.children.count; i++) {
            ResultType(GroundArg, charptr) arg = createGroundArgFromSolsType(&constructor->as.type.children.at[i].type, scope);
            if (arg.error) {
                return Error(GroundProgram, charptr, arg.as.error);
            }
            groundAddReferenceToInstruction(&constructorInst, arg.as.success);
            groundAddReferenceToInstruction(&constructorInst, groundCreateReference(DIRREF, constructor->as.type.children.at[i].name));
        }
        groundAddInstructionToProgram(&structDef, constructorInst);

        GroundInstruction constructorSelf = groundCreateInstruction(INIT);
        groundAddReferenceToInstruction(&constructorSelf, groundCreateReference(DIRREF, "self"));
        groundAddReferenceToInstruction(&constructorSelf, groundCreateReference(TYPEREF, node->as.idName));
        groundAddInstructionToProgram(&structDef, constructorSelf);

        SolsScope childScope = copySolsScope(scope);
        addVariableToScope(&childScope, "self", type);

        // Modify self so that all members are not private or protected
        SolsVariable* variable = findSolsVariable(&childScope, "self");
        if (variable == NULL) {
            return Error(GroundProgram, charptr, "Failed to find self variable (this should never happen)");
        }
        for (size_t i = 0; i < variable->typeinfo.children.count; i++) {
            variable->typeinfo.children.at[i].type.metadata.isPrivate = false;
            variable->typeinfo.children.at[i].type.metadata.isProtected = false;
        }

        for (size_t i = 0; i < constructor->as.type.children.count; i++) {
            addVariableToScope(&childScope, constructor->as.type.children.at[i].name, constructor->as.type.children.at[i].type);
        }

        ResultType(GroundProgram, charptr) constructorCode = generateCode(&constructor->children.at[0], &childScope);
        if (constructorCode.error) {
            return Error(GroundProgram, charptr, constructorCode.as.error);
        }
        for (size_t i = 0; i < constructorCode.as.success.size; i++) {
            groundAddInstructionToProgram(&structDef, constructorCode.as.success.instructions[i]);
        }
        GroundInstruction ret = groundCreateInstruction(RETURN);
        groundAddReferenceToInstruction(&ret, groundCreateReference(VALREF, "self"));
        groundAddInstructionToProgram(&structDef, ret);
        groundAddInstructionToProgram(&structDef, groundCreateInstruction(ENDFUN));

        *constructor->as.type.returnType = type;
        constructor->as.type.returnType->type = STT_OBJECT;

        addChildToSolsType(&type, constructor->as.type, "constructor");
        addVariableToScope(scope, constructorName.str, constructor->as.type);
    }

    // Add to scope
    addVariableToScope(scope, node->as.idName, type);

    // Combine into one program
    for (size_t i = 0; i < structDef.size; i++) {
        groundAddInstructionToProgram(&constants, structDef.instructions[i]);
    }


    return Success(GroundProgram, charptr, constants);
}

ResultType(Nothing, charptr) resolveGeneric(char* genericName, SolsType* oldType, SolsType newType);
ResultType(Nothing, charptr) resolveGeneric(char* genericName, SolsType* oldType, SolsType newType) {
    if ((oldType->type == STT_UNKNOWN
         || oldType->type == STT_GENERIC
         || (oldType->type == STT_TEMPLATE && oldType->metadata.isGenericField))
        && oldType->identifierType != NULL
        && strcmp(oldType->identifierType, genericName) == 0)
    {
        ResultType(SolsType, charptr) copy = copySolsType(&newType);
        if (copy.error) {
            return Error(Nothing, charptr, copy.as.error);
        }
        *oldType = copy.as.success;
        return Success(Nothing, charptr, {});
    }

    for (size_t i = 0; i < oldType->children.count; i++) {
        ResultType(Nothing, charptr) result = resolveGeneric(genericName, &oldType->children.at[i].type, newType);
        if (result.error) {
            return Error(Nothing, charptr, result.as.error);
        }
    }

    if (oldType->returnType != NULL && oldType->returnType->type != STT_NONE) {
        ResultType(Nothing, charptr) result = resolveGeneric(genericName, oldType->returnType, newType);
        if (result.error) {
            return Error(Nothing, charptr, result.as.error);
        }
    }

    return Success(Nothing, charptr, {});
}

ResultType(Nothing, charptr) resolveNodeGeneric(char* genericName, SolsNode* node, SolsType newType);
ResultType(Nothing, charptr) resolveNodeGeneric(char* genericName, SolsNode* node, SolsType newType) {
    if (node == NULL) {
        return Error(Nothing, charptr, "Node is null");
    }
    switch (node->type) {
        case SNT_TYPE:
        case SNT_LAMBDA:
        case SNT_DEF:
        case SNT_CONSTRUCTOR:
        case SNT_DESTRUCTOR:
        case SNT_DUPLICATOR:
        case SNT_NEW:
        case SNT_STRUCT_AS: {
            ResultType(Nothing, charptr) result = resolveGeneric(genericName, &node->as.type, newType);
            if (result.error) {
                return Error(Nothing, charptr, result.as.error);
            }
            break;
        }
        default:
            break;
    }

    for (size_t i = 0; i < node->children.count; i++) {
        ResultType(Nothing, charptr) result = resolveNodeGeneric(genericName, &node->children.at[i], newType);
        if (result.error) {
            return Error(Nothing, charptr, result.as.error);
        }
    }

    return Success(Nothing, charptr, {});
}

// Call this function when a generic struct is being used, and a new node needs to be generated
// node is the generic call node
ResultType(GroundProgram, charptr) generateGenericInitNode(SolsNode* node, SolsScope* scope) {
    SolsType* genericType = &node->as.type;

    // Create a derived (mangled) type name from the base type + arguments
    ResultType(GroundArg, charptr) argName = createGroundArgFromSolsType(genericType, scope);
    if (argName.error) {
        return Error(GroundProgram, charptr, argName.as.error);
    }
    node->accessArg = argName.as.success;

    // Already monomorphized — just return a type reference
    SolsVariable* variable = findSolsVariable(scope, argName.as.success.value.refName);
    if (variable != NULL) {
        return Success(GroundProgram, charptr, groundCreateProgram());
    }

    // Find the generic struct definition
    variable = findSolsVariable(scope, genericType->identifierType);
    if (variable == NULL) {
        return Error(GroundProgram, charptr, "Failed to find generic struct");
    }
    if (!variable->typeinfo.metadata.isGenericStruct) {
        return Error(GroundProgram, charptr, "Specified type is not a generic struct");
    }
    SolsType type = ({
        ResultType(SolsType, charptr) _result = copySolsType(&variable->typeinfo);
        if (_result.error) {
            return Error(GroundProgram, charptr, _result.as.error);
        }
        _result.as.success;
    });
    if (type.metadata.genericStructNode == NULL) {
        return Error(GroundProgram, charptr, "Generic struct node is null (this should never happen)");
    }
    if (genericType->genericChildren.count != type.metadata.genericStructNode->children.at[0].children.count) {
        return Error(GroundProgram, charptr, "Generic struct node has wrong number of arguments");
    }
    SolsNode* genericStructNode = type.metadata.genericStructNode;
    // Deep-copy the node so we don't mutate the original AST
    SolsNode concreteStructNode = deepCopySolsNode(*type.metadata.genericStructNode);

    for (size_t i = 0; i < genericType->genericChildren.count; i++) {
        char* genericFieldName = genericStructNode->children.at[0].children.at[i].as.idName;
        SolsType concreteType = genericType->genericChildren.at[i];

        ResultType(Nothing, charptr) result = resolveGeneric(genericFieldName, &type, concreteType);
        if (result.error) {
            return Error(GroundProgram, charptr, result.as.error);
        }

        result = resolveNodeGeneric(genericFieldName, &concreteStructNode, concreteType);
        if (result.error) {
            return Error(GroundProgram, charptr, result.as.error);
        }
    }

    // Rename type references from the short name to the mangled concrete name
    // so that resolveValueType finds the concrete instance in the scope
    renameNodeTypeReferences(&concreteStructNode, genericStructNode->as.idName, argName.as.success.value.refName);

    // Now run struct codegen on the patched copy
    // (renaming it first so it gets a unique type name in Ground)
    concreteStructNode.as.idName = argName.as.success.value.refName;
    concreteStructNode.children.at[0].children.count = 0;
    return generateStructNode(&concreteStructNode, scope);
}

ResultType(GroundProgram, charptr) generateNewNode(SolsNode* node, SolsScope* scope) {
    GroundProgram program = groundCreateProgram();
    GroundInstruction inst = groundCreateInstruction(INIT);
    ResultType(GroundArg, charptr) arg = createGroundArgFromSolsType(&node->as.type, scope);
    if (arg.error) {
        return Error(GroundProgram, charptr, arg.as.error);
    }
    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for tmp identifier");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_NEW_%zu", scope->tmpCounter++);
    node->accessArg = groundCreateReference(VALREF, tmpId);
    groundAddReferenceToInstruction(&inst, groundCreateReference(DIRREF, tmpId));
    groundAddReferenceToInstruction(&inst, arg.as.success);
    groundAddInstructionToProgram(&program, inst);
    return Success(GroundProgram, charptr, program);
}

ResultType(GroundProgram, charptr) generateDotNode(SolsNode* node, SolsScope* scope) {
    GroundProgram program = groundCreateProgram();
    GroundInstruction inst = groundCreateInstruction(GETFIELD);
    groundAddReferenceToInstruction(&inst, node->children.at[0].accessArg);
    groundAddReferenceToInstruction(&inst, groundCreateReference(DIRREF, node->children.at[1].as.idName));
    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for tmp identifier");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_DOT_%zu", scope->tmpCounter++);
    node->accessArg = groundCreateReference(VALREF, tmpId);
    groundAddReferenceToInstruction(&inst, groundCreateReference(DIRREF, tmpId));
    groundAddInstructionToProgram(&program, inst);
    return Success(GroundProgram, charptr, program);

}

ResultType(GroundProgram, charptr) generateEnumNode(SolsNode* node, SolsScope* scope) {
    GroundProgram program = groundCreateProgram();
    SolsType type = ({
        ResultType(SolsType, charptr) _result = createSolsType(STT_OBJECT);
        if (_result.error) {
            return Error(GroundProgram, charptr, _result.as.error);
        }
        _result.as.success;
    });
    type.metadata.isEnum = true;
    GroundInstruction inst = groundCreateInstruction(STRUCT);
    Estr enumName = CREATE_ESTR(node->as.idName);
    APPEND_ESTR(enumName, "_SOLS_ENUM_STRUCT");
    groundAddReferenceToInstruction(&inst, groundCreateReference(TYPEREF, enumName.str));
    groundAddInstructionToProgram(&program, inst);
    for (int64_t i = 0; i < node->children.count; i++) {

        // Add to type for type system
        SolsType childType = ({
            ResultType(SolsType, charptr) _result = createSolsType(STT_INT);
            if (_result.error) {
                return Error(GroundProgram, charptr, _result.as.error);
            }
            _result.as.success;
        });
        childType.metadata.isProtected = true;
        addChildToSolsType(&type, childType, node->children.at[i].as.idName);

        // Generate code
        GroundInstruction enumInst = groundCreateInstruction(SET);
        groundAddReferenceToInstruction(&enumInst, groundCreateReference(DIRREF, node->children.at[i].as.idName));
        groundAddValueToInstruction(&enumInst, groundCreateValue(INT, i));
        groundAddInstructionToProgram(&program, enumInst);
    }

    addVariableToScope(scope, node->as.idName, type);

    groundAddInstructionToProgram(&program, groundCreateInstruction(ENDSTRUCT));
    GroundInstruction init = groundCreateInstruction(INIT);
    groundAddReferenceToInstruction(&init, groundCreateReference(DIRREF, node->as.idName));
    groundAddReferenceToInstruction(&init, groundCreateReference(TYPEREF, enumName.str));
    groundAddInstructionToProgram(&program, init);
    return Success(GroundProgram, charptr, program);
}

ResultType(GroundProgram, charptr) generateAsNode(SolsNode* node, SolsScope* scope) {
    ResultType(SolsType, charptr) targetType = getNodeType(node, scope);
    if (targetType.error) {
        return Error(GroundProgram, charptr, targetType.as.error);
    }
    ResultType(SolsType, charptr) sourceType = getNodeType(&node->children.at[0], scope);
    if (sourceType.error) {
        return Error(GroundProgram, charptr, sourceType.as.error);
    }

    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Failed to allocate memory for tmp identifier");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_AS_%zu", scope->tmpCounter++);
    node->accessArg = groundCreateReference(VALREF, tmpId);

    switch (sourceType.as.success.type) {
        case STT_OBJECT: {
            Estr methodName = CREATE_ESTR("");
            if (targetType.as.success.identifierType != NULL) {
                methodName = CREATE_ESTR(targetType.as.success.identifierType);
            } else {
                switch (targetType.as.success.type) {
                    case STT_INT:
                        methodName = CREATE_ESTR("int");
                        break;
                    case STT_STRING:
                        methodName = CREATE_ESTR("string");
                        break;
                    case STT_DOUBLE:
                        methodName = CREATE_ESTR("double");
                        break;
                    case STT_BOOL:
                        methodName = CREATE_ESTR("bool");
                        break;
                    case STT_CHAR:
                        methodName = CREATE_ESTR("char");
                        break;
                    case STT_FUN:
                    case STT_TEMPLATE:
                    case STT_OBJECT:
                    case STT_UNKNOWN:
                    case STT_NONE:
                        // FIXME handle anonymous stuff later
                        return Error(GroundProgram, charptr, "FIXME anonymous types are not yet implemented");
                        break;
                }
            }

            APPEND_ESTR(methodName, "_SOLS_AS");

            GroundProgram gp = groundCreateProgram();
            GroundInstruction inst = groundCreateInstruction(CALLMETHOD);
            groundAddReferenceToInstruction(&inst, groundCreateReference(DIRREF, node->children.at[0].accessArg.value.refName));
            groundAddReferenceToInstruction(&inst, groundCreateReference(FNREF, methodName.str));
            groundAddReferenceToInstruction(&inst, groundCreateReference(DIRREF, tmpId));
            groundAddInstructionToProgram(&gp, inst);
            return Success(GroundProgram, charptr, gp);
        }
        default: {
            return Error(GroundProgram, charptr, "FIXME implement casting from non-object types");
        }
    }
}

ResultType(GroundProgram, charptr) generateSizeOfNode(SolsNode* node, SolsScope* scope) {
    char* tmpId = malloc(sizeof(char) * 64);
    if (tmpId == NULL) {
        return Error(GroundProgram, charptr, "Couldn't allocate memory for temporary identifier");
    }
    snprintf(tmpId, 64, "__SOLS_TMP_SIZEOF_%zu", scope->tmpCounter++);
    node->accessArg = groundCreateReference(VALREF, tmpId);

    ResultType(SolsType, charptr) type = getNodeType(&node->children.at[0], scope);
    if (type.error) {
        return Error(GroundProgram, charptr, type.as.error);
    }

    GroundProgram gp = groundCreateProgram();

    switch (type.as.success.type) {
        case STT_STRING: {
            GroundInstruction gi = groundCreateInstruction(GETSTRSIZE);
            groundAddReferenceToInstruction(&gi, node->children.at[0].accessArg);
            groundAddReferenceToInstruction(&gi, groundCreateReference(DIRREF, tmpId));
            groundAddInstructionToProgram(&gp, gi);
            break;
        }
        case STT_OBJECT: {
            GroundInstruction gi = groundCreateInstruction(GETFIELD);
            groundAddReferenceToInstruction(&gi, node->children.at[0].accessArg);
            groundAddReferenceToInstruction(&gi, groundCreateReference(DIRREF, "size"));
            groundAddReferenceToInstruction(&gi, groundCreateReference(DIRREF, tmpId));
            groundAddInstructionToProgram(&gp, gi);
            break;
        }
        default: {
            return Error(GroundProgram, charptr, "No");
        }
    }

    return Success(GroundProgram, charptr, gp);
}

static ResultType(Nothing, charptr) resolveGenericTypesInSolsType(SolsType* type, SolsScope* scope, GroundProgram* structDefs, SolsNode* debugNode) {
    if (type == NULL) {
        return Success(Nothing, charptr, {});
    }

    for (size_t i = 0; i < type->genericChildren.count; i++) {
        ResultType(Nothing, charptr) res = resolveGenericTypesInSolsType(&type->genericChildren.at[i], scope, structDefs, debugNode);
        if (res.error) return res;
    }

    for (size_t i = 0; i < type->children.count; i++) {
        ResultType(Nothing, charptr) res = resolveGenericTypesInSolsType(&type->children.at[i].type, scope, structDefs, debugNode);
        if (res.error) return res;
    }

    if (type->returnType != NULL) {
        ResultType(Nothing, charptr) res = resolveGenericTypesInSolsType(type->returnType, scope, structDefs, debugNode);
        if (res.error) return res;
    }

    if (type->type == STT_GENERIC) {
        // If it has 0 generic arguments, it's not a concrete generic type reference
        // (it might be a placeholder/template name like MyStruct without arguments,
        // or a generic parameter like T).
        if (type->genericChildren.count == 0) {
            return Success(Nothing, charptr, {});
        }

        ResultType(GroundArg, charptr) argName = createGroundArgFromSolsType(type, scope);
        if (argName.error) {
            return Error(Nothing, charptr, argName.as.error);
        }

        SolsVariable* variable = findSolsVariable(scope, argName.as.success.value.refName);
        if (variable == NULL) {
            variable = findSolsVariable(scope, type->identifierType);
            if (variable == NULL) {
                Estr estr = CREATE_ESTR("Failed to find generic struct ");
                APPEND_ESTR(estr, type->identifierType);
                return Error(Nothing, charptr, estr.str);
            }
            if (!variable->typeinfo.metadata.isGenericStruct) {
                return Error(Nothing, charptr, "Specified type is not a generic struct");
            }
            SolsType structType = ({
                ResultType(SolsType, charptr) _result = copySolsType(&variable->typeinfo);
                if (_result.error) {
                    return Error(Nothing, charptr, _result.as.error);
                }
                _result.as.success;
            });
            if (structType.metadata.genericStructNode == NULL) {
                return Error(Nothing, charptr, "Generic struct node is null");
            }
            if (type->genericChildren.count != structType.metadata.genericStructNode->children.at[0].children.count) {
                return Error(Nothing, charptr, "Generic struct node has wrong number of arguments");
            }
            SolsNode* genericStructNode = structType.metadata.genericStructNode;
            SolsNode concreteStructNode = deepCopySolsNode(*structType.metadata.genericStructNode);

            for (size_t i = 0; i < type->genericChildren.count; i++) {
                char* genericFieldName = genericStructNode->children.at[0].children.at[i].as.idName;
                SolsType concreteType = type->genericChildren.at[i];

                ResultType(Nothing, charptr) result = resolveGeneric(genericFieldName, &structType, concreteType);
                if (result.error) {
                    return Error(Nothing, charptr, result.as.error);
                }

                result = resolveNodeGeneric(genericFieldName, &concreteStructNode, concreteType);
                if (result.error) {
                    return Error(Nothing, charptr, result.as.error);
                }
            }

            renameNodeTypeReferences(&concreteStructNode, genericStructNode->as.idName, argName.as.success.value.refName);

            concreteStructNode.as.idName = argName.as.success.value.refName;
            concreteStructNode.children.at[0].children.count = 0;

            ResultType(GroundProgram, charptr) generatedStruct = generateStructNode(&concreteStructNode, scope);
            if (generatedStruct.error) {
                return Error(Nothing, charptr, generatedStruct.as.error);
            }

            for (size_t j = 0; j < generatedStruct.as.success.size; j++) {
                groundAddInstructionToProgram(structDefs, generatedStruct.as.success.instructions[j]);
            }
        }
    }

    return Success(Nothing, charptr, {});
}

static ResultType(Nothing, charptr) resolveGenericTypesInAST(SolsNode* node, SolsScope* scope, GroundProgram* structDefs) {
    if (node == NULL) {
        return Success(Nothing, charptr, {});
    }

    if (node->type == SNT_TYPE || node->type == SNT_DEF || node->type == SNT_NEW || node->type == SNT_GENERIC_INIT) {
        ResultType(Nothing, charptr) res = resolveGenericTypesInSolsType(&node->as.type, scope, structDefs, node);
        if (res.error) return res;
    }

    if (node->type == SNT_STRUCT_AS) {
        if (node->children.count > 0) {
            ResultType(Nothing, charptr) res = resolveGenericTypesInAST(&node->children.at[0], scope, structDefs);
            if (res.error) return res;
        }
    }

    bool isGenericStructTemplate = (node->type == SNT_STRUCT && node->children.count > 0 && node->children.at[0].type == SNT_GENERIC && node->children.at[0].children.count > 0);
    
    if (!isGenericStructTemplate) {
        for (size_t i = 0; i < node->children.count; i++) {
            ResultType(Nothing, charptr) res = resolveGenericTypesInAST(&node->children.at[i], scope, structDefs);
            if (res.error) return res;
        }
    }

    return Success(Nothing, charptr, {});
}

ResultType(GroundProgram, charptr) generateCode(SolsNode* node, SolsScope* scope) {

    GroundProgram program = groundCreateProgram();

    if (node->type == SNT_ROOT) {
        // 1. Generate code for all SNT_STRUCT, SNT_USE, and SNT_LOCAL_USE children first (this registers them in scope and emits their definitions)
        for (size_t i = 0; i < node->children.count; i++) {
            if (node->children.at[i].type == SNT_STRUCT ||
                node->children.at[i].type == SNT_USE ||
                node->children.at[i].type == SNT_LOCAL_USE) {
                ResultType(GroundProgram, charptr) generated = generateCode(&node->children.at[i], scope);
                if (generated.error) {
                    return Error(GroundProgram, charptr, createCodegenError(&node->children.at[i], generated.as.error));
                }
                for (size_t j = 0; j < generated.as.success.size; j++) {
                    groundAddInstructionToProgram(&program, generated.as.success.instructions[j]);
                }
            }
        }

        // 2. Resolve and monomorphize all generic types referenced in the entire AST
        GroundProgram structDefs = groundCreateProgram();
        ResultType(Nothing, charptr) res = resolveGenericTypesInAST(node, scope, &structDefs);
        if (res.error) {
            return Error(GroundProgram, charptr, res.as.error);
        }
        for (size_t j = 0; j < structDefs.size; j++) {
            groundAddInstructionToProgram(&program, structDefs.instructions[j]);
        }

        // 3. Generate code for the remaining children
        for (size_t i = 0; i < node->children.count; i++) {
            if (node->children.at[i].type != SNT_STRUCT &&
                node->children.at[i].type != SNT_USE &&
                node->children.at[i].type != SNT_LOCAL_USE) {
                ResultType(GroundProgram, charptr) generated = generateCode(&node->children.at[i], scope);
                if (generated.error) {
                    return Error(GroundProgram, charptr, createCodegenError(&node->children.at[i], generated.as.error));
                }
                for (size_t j = 0; j < generated.as.success.size; j++) {
                    groundAddInstructionToProgram(&program, generated.as.success.instructions[j]);
                }
            }
        }

        return Success(GroundProgram, charptr, program);
    }

    SolsScope backupScope = {NULL, 0};

    if (node->type != SNT_IF && node->type != SNT_WHILE && node->type != SNT_LAMBDA &&
        node->type != SNT_DEF && node->type != SNT_STRUCT && node->type != SNT_NEW) {
        if (node->type == SNT_CODE_BLOCK) {
            backupScope = *scope;
            SolsScope newScope = copySolsScope(scope);
            *scope = newScope;
        }
        // Generate code for all children before generating this node's code
        for (size_t i = 0; i < node->children.count; i++) {
            if (node->type == SNT_OP_SET && i == 0) {
                continue; // Don't evaluate the left of set, just the right
            }
            ResultType(GroundProgram, charptr) generated = generateCode(&node->children.at[i], scope);
            if (generated.error) {
                return Error(GroundProgram, charptr, createCodegenError(&node->children.at[i], generated.as.error));
            }
            for (size_t j = 0; j < generated.as.success.size; j++) {
                groundAddInstructionToProgram(&program, generated.as.success.instructions[j]);
            }
        }
        if (node->type == SNT_CODE_BLOCK) {
            destroySolsScope(scope);
            *scope = backupScope;
        }
    }

    // Now generate code for this node
    switch (node->type) {
        case SNT_PUTS: generate(Puts);
        case SNT_LITERAL: generate(Literal);
        case SNT_OP_SET: generate(Set);
        case SNT_OP_ADD: generate(Add);
        case SNT_OP_SUB: generate(Sub);
        case SNT_OP_MUL: generate(Mul);
        case SNT_OP_DIV: generate(Div);
        case SNT_OP_EQUAL: generate(Equal);
        case SNT_OP_INEQUAL: generate(Inequal);
        case SNT_OP_GREATER: generate(Greater);
        case SNT_OP_EQGREATER: generate(EqGreater);
        case SNT_OP_LESSER: generate(Lesser);
        case SNT_OP_EQLESSER: generate(EqLesser);
        case SNT_EXPR_IN_PAREN: generate(ExprInParen);
        case SNT_CODE_BLOCK: generate(CodeBlock);
        case SNT_IF: generate(If);
        case SNT_WHILE: generate(While);
        case SNT_LAMBDA: generate(Lambda);
        case SNT_DEF: generate(Def);
        case SNT_FUNCTION_CALL: generate(FunctionCall);
        case SNT_RETURN: generate(Return);
        case SNT_USE: generate(Use);
        case SNT_LOCAL_USE: generate(LocalUse);
        case SNT_GROUND: generate(InlineGround);
        case SNT_STRUCT: generate(Struct);
        case SNT_NEW: generate(New);
        case SNT_DOT: generate(Dot);
        case SNT_ENUM: generate(Enum);
        case SNT_GENERIC_INIT: generate(GenericInit);
        case SNT_AS: generate(As);
        case SNT_SIZE_OF: generate(SizeOf);
    }
    return Success(GroundProgram, charptr, program);
}
