#include "SolsType.h"
#include "../include/error.h"
#include "../include/estr.h"
#include <groundvm.h>
#include <string.h>

ResultType(SolsType, charptr) createSolsType(SolsTypeType in) {
    SolsTypeField* ptr = malloc(sizeof(SolsTypeField) * 32);
    if (ptr == NULL) {
        return Error(SolsType, charptr, "Couldn't allocate memory (in createSolsType() function)");
    }
    SolsType type = {
        .type = in == STT_GENERIC ? STT_TEMPLATE : in,
        .identifierType = NULL,
        .returnType = NULL,
        .children.capacity = 32,
        .children.count = 0,
        .children.at = ptr,
        .genericChildren.at = NULL,
        .genericChildren.capacity = 0,
        .genericChildren.count = 0,
        .typeIsKnown = true,
        .needsGroundStruct = false,
        .metadata.isPrivate = false,
        .metadata.isProtected = false,
        .metadata.isEnum = false,
        .metadata.isGenericField = in == STT_GENERIC,
        .metadata.isGenericStruct = false,
        .metadata.genericStructNode = NULL
    };
    return Success(SolsType, charptr, type);
}

ResultType(SolsType, charptr) createIdentifiedSolsType(char* in) {
    char* copy = malloc(strlen(in) + 1);
    if (copy == NULL) {
        return Error(SolsType, charptr, "Couldn't allocate memory (in createIdentifiedSolsType() function)");
    }
    strcpy(copy, in);
    return Success(SolsType, charptr, ((SolsType) {
        .type = STT_UNKNOWN,
        .identifierType = copy,
        .returnType = NULL,
        .children.capacity = 0,
        .children.count = 0,
        .children.at = NULL,
        .genericChildren.at = NULL,
        .genericChildren.capacity = 0,
        .genericChildren.count = 0,
        .typeIsKnown = false,
        .needsGroundStruct = false,
        .metadata.isPrivate = false,
        .metadata.isProtected = false,
        .metadata.isEnum = false,
        .metadata.isGenericField = false,
        .metadata.isGenericStruct = false,
        .metadata.genericStructNode = NULL
    }));
}

ResultType(SolsType, charptr) copySolsType(SolsType* type) {
    SolsType ret = {
        .type = type->type,
        .identifierType = NULL,
        .typeIsKnown = type->typeIsKnown,
        .needsGroundStruct = type->needsGroundStruct,
        .returnType = NULL,
        .children.count = type->children.count,
        .children.capacity = type->children.capacity,
        .children.at = NULL,
        .genericChildren.count = type->genericChildren.count,
        .genericChildren.capacity = type->genericChildren.capacity,
        .genericChildren.at = NULL,
        .metadata = type->metadata
    };

    if (type->identifierType != NULL) {
        ret.identifierType = malloc(strlen(type->identifierType) + 1);
        if (ret.identifierType == NULL) {
            return Error(SolsType, charptr, "Couldn't allocate memory (in copySolsType() function)");
        }
        strcpy(ret.identifierType, type->identifierType);
    }

    if (type->returnType != NULL && type->returnType->type != STT_NONE) {
        ResultType(SolsType, charptr) copiedReturn = copySolsType(type->returnType);
        if (copiedReturn.error) {
            Estr err = CREATE_ESTR(copiedReturn.as.error);
            APPEND_ESTR(err, " (in copySolsType() function)");
            return Error(SolsType, charptr, err.str);
        }

        ret.returnType = malloc(sizeof(SolsType));
        if (ret.returnType == NULL) {
            return Error(SolsType, charptr, "Couldn't allocate memory (in copySolsType() function)");
        }
        *ret.returnType = copiedReturn.as.success;
    }

    if (type->children.capacity > 0) {
        SolsTypeField* ptr = malloc(sizeof(SolsTypeField) * type->children.capacity);
        if (ptr == NULL) {
            return Error(SolsType, charptr, "Couldn't allocate memory (in copySolsType() function)");
        }
        ret.children.at = ptr;
    }

    for (size_t i = 0; i < type->children.count; i++) {
        ResultType(SolsType, charptr) copied = copySolsType(&type->children.at[i].type);
        if (copied.error) {
            Estr err = CREATE_ESTR(copied.as.error);
            APPEND_ESTR(err, " (in copySolsType() function)");
            return Error(SolsType, charptr, err.str);
        }
        ret.children.at[i].type = copied.as.success;

        if (type->children.at[i].name == NULL) {
            ret.children.at[i].name = NULL;
        } else {
            ret.children.at[i].name = malloc(strlen(type->children.at[i].name) + 1);
            if (ret.children.at[i].name == NULL) {
                return Error(SolsType, charptr, "Couldn't allocate memory (in copySolsType() function)");
            }
            strcpy(ret.children.at[i].name, type->children.at[i].name);
        }
    }

    if (type->genericChildren.capacity > 0) {
        SolsType* ptr = malloc(sizeof(SolsType) * type->genericChildren.capacity);
        if (ptr == NULL) {
            return Error(SolsType, charptr, "Couldn't allocate memory (in copySolsType() function)");
        }
        ret.genericChildren.at = ptr;
    }

    for (size_t i = 0; i < type->genericChildren.count; i++) {
        ResultType(SolsType, charptr) copied = copySolsType(&type->genericChildren.at[i]);
        if (copied.error) {
            Estr err = CREATE_ESTR(copied.as.error);
            APPEND_ESTR(err, " (in copySolsType() function)");
            return Error(SolsType, charptr, err.str);
        }
        ret.genericChildren.at[i] = copied.as.success;
    }

    return Success(SolsType, charptr, ret);
}
/*
ResultType(SolsType, charptr) copySolsType(SolsType* type) {
    SolsType ret = { .type = type->type, .children.count = type->children.count, .children.capacity = type->children.capacity};

    // Allocate memory
    SolsTypeField* ptr = malloc(sizeof(SolsTypeField) * type->children.capacity);
    if (ptr == NULL) {
        return Error(SolsType, charptr, "Couldn't allocate memory (in copySolsType() function)");
    }
    ret.children.at = ptr;

    // Deep copy values
    for (size_t i = 0; i < type->children.count; i++) {
        // Copy the SolsType value
        ResultType(SolsType, charptr) copied = copySolsType(&type->children.at[i].type);
        if (copied.error) {
            Estr err = CREATE_ESTR(copied.as.error);
            APPEND_ESTR(err, " (in addChildToSolsType() function)");
            return Error(SolsType, charptr, err.str);
        }
        ret.children.at[i].type = copied.as.success;

        // Copy the name
        if (type->children.at[i].name == NULL) {
            ret.children.at[i].name = NULL;
        } else {
            ret.children.at[i].name = malloc(strlen(type->children.at[i].name) + 1);
            if (ret.children.at[i].name == NULL) {
                return Error(SolsType, charptr, "Couldn't allocate memory (in copySolsType() function)");
            }
            strcpy(ret.children.at[i].name, type->children.at[i].name);
        }
    }
    return Success(SolsType, charptr, ret);
}
*/

ResultType(Nothing, charptr) addChildToSolsType(SolsType* type, SolsType child, const char* name) {
    if (type->children.capacity < type->children.count + 1) {
        type->children.capacity *= 2;
        SolsTypeField* ptr = realloc(type->children.at, sizeof(SolsTypeField) * type->children.capacity);
        if (ptr == NULL) {
            return Error(Nothing, charptr, "Couldn't allocate memory (in addChildToSolsType() function)");
        }
        type->children.at = ptr;
    }
    ResultType(SolsType, charptr) copied = copySolsType(&child);
    if (copied.error) {
        Estr err = CREATE_ESTR(copied.as.error);
        APPEND_ESTR(err, " (in addChildToSolsType() function)");
        return Error(Nothing, charptr, err.str);
    }
    type->children.at[type->children.count].type = copied.as.success;
    if (name == NULL) {
        type->children.at[type->children.count].name = NULL;
    } else {
        type->children.at[type->children.count].name = malloc(strlen(name) + 1);
        strcpy(type->children.at[type->children.count].name, name);
    }
    type->children.count++;

    return Success(Nothing, charptr, {});
}

void freeSolsType(SolsType* type) {
    for (size_t i = 0; i < type->children.count; i++) {
        // Free the name
        if (type->children.at[i].name != NULL) {
            free(type->children.at[i].name);
        }

        // Free the child SolsTypes
        freeSolsType(&type->children.at[i].type);
    }
    // Free the field itself
    free(type->children.at);
    type->children.at = NULL;

    // Set count and capacity to zero
    type->children.count = 0;
    type->children.capacity = 0;
}

bool compareTypes(SolsType* left, SolsType* right) {
    if (left->type != right->type) {
        return false;
    }
    switch (left->type) {
        case STT_OBJECT: {
            if (left->children.count != right->children.count) {
                return false;
            }
            for (size_t i = 0; i < left->children.count; i++) {
                if (strcmp(left->children.at[i].name, right->children.at[i].name) != 0) {
                    return false;
                }
                if (compareTypes(&left->children.at[i].type, &right->children.at[i].type) == false) {
                    return false;
                }
            }
            return true;
        }
        case STT_TEMPLATE: {
            if (left->children.count != right->children.count) {
                return false;
            }
            for (size_t i = 0; i < left->children.count; i++) {
                if (strcmp(left->children.at[i].name, right->children.at[i].name) != 0) {
                    return false;
                }
                if (compareTypes(&left->children.at[i].type, &right->children.at[i].type) == false) {
                    return false;
                }
            }
            return true;

        }
        case STT_FUN: {
            if (left->children.count != right->children.count) {
                return false;
            }
            for (size_t i = 0; i < left->children.count; i++) {
                if (compareTypes(&left->children.at[i].type, &right->children.at[i].type) == false) {
                    return false;
                }
            }
            return true;
        }
        default: return true;
    }
}

ResultType(GroundArg, charptr) createGroundArgFromSolsType(SolsType* type, struct SolsScope* scope) {
    switch (type->type) {
        case STT_INT: {
            return Success(GroundArg, charptr, groundCreateReference(TYPEREF, "int"));
        }
        case STT_DOUBLE: {
            return Success(GroundArg, charptr, groundCreateReference(TYPEREF, "double"));
        }
        case STT_STRING: {
            return Success(GroundArg, charptr, groundCreateReference(TYPEREF, "string"));
        }
        case STT_BOOL: {
            return Success(GroundArg, charptr, groundCreateReference(TYPEREF, "bool"));
        }
        case STT_CHAR: {
            return Success(GroundArg, charptr, groundCreateReference(TYPEREF, "char"));
        }
        case STT_FUN: {
            return Success(GroundArg, charptr, groundCreateReference(TYPEREF, "function"));
        }
        case STT_TEMPLATE: {
            return Success(GroundArg, charptr, groundCreateReference(TYPEREF, "struct"));
        }
        case STT_OBJECT: {
            if (!type->needsGroundStruct) {
                return Success(GroundArg, charptr, groundCreateReference(TYPEREF, type->identifierType));
            } else {
                // FIXME do this later
                return Error(GroundArg, charptr, "Anonymous structs are not supported yet");
            }
        }
        case STT_UNKNOWN: {
            if (!type->needsGroundStruct) {
                return Success(GroundArg, charptr, groundCreateReference(TYPEREF, type->identifierType));
            } else {
                // FIXME do this later
                return Error(GroundArg, charptr, "Anonymous structs are not supported yet");
            }
        }
        case STT_NONE: {
            return Success(GroundArg, charptr, groundCreateReference(TYPEREF, "none"));
        }
        case STT_GENERIC: {
            Estr typeName = CREATE_ESTR(type->identifierType);
            APPEND_ESTR(typeName, "_SOLS_GENERIC_");
            for (size_t i = 0; i < type->genericChildren.count; i++) {
                ResultType(GroundArg, charptr) arg = createGroundArgFromSolsType(&type->genericChildren.at[i], scope);
                if (arg.error) {
                    return Error(GroundArg, charptr, arg.as.error);
                }
                APPEND_ESTR(typeName, arg.as.success.value.refName);
                APPEND_ESTR(typeName, "_");
            }
            return Success(GroundArg, charptr, groundCreateReference(TYPEREF, typeName.str));
        }
    }
    return Error(GroundArg, charptr, "How did we get here?");
}

ResultType(SolsType, charptr) findStructMemberType(SolsType* type, char* member) {
    for (size_t i = 0; i < type->children.count; i++) {
        if (strcmp(type->children.at[i].name, member) == 0) {
            return Success(SolsType, charptr, type->children.at[i].type);
        }
    }
    return Error(SolsType, charptr, "Could not find member");
}

void printSolsType(SolsType* type) {
    printf("Type: ");
    switch (type->type) {
        case STT_INT:
            printf("int");
            break;
        case STT_DOUBLE:
            printf("double");
            break;
        case STT_STRING:
            printf("string");
            break;
        case STT_BOOL:
            printf("bool");
            break;
        case STT_CHAR:
            printf("char");
            break;
        case STT_FUN:
            printf("fun");
            break;
        case STT_TEMPLATE:
            printf("template");
            break;
        case STT_OBJECT:
            printf("object");
            break;
        case STT_UNKNOWN:
            printf("(unknown)");
            break;
        case STT_NONE:
            printf("(none)");
            break;
        case STT_GENERIC:
            printf("(generic");
            break;
    }

    if (type->returnType != NULL) {
        printf("\nReturn type: ");
        printSolsType(type->returnType);
    }

    if (type->children.count > 0) {
        printf("\nChildren {");
        for (size_t i = 0; i < type->children.count; i++) {
            if (type->children.at[i].name != NULL) {
                printf("\nName: %s", type->children.at[i].name);
            }
            printf("\nType: ");
            printSolsType(&type->children.at[i].type);
        }
        printf("}");
    }
}

ResultType(Nothing, charptr) addGenericFieldToType(SolsType* type, SolsType field) {

    if (type->genericChildren.at == NULL) {
        type->genericChildren.at = malloc(sizeof(SolsType) * 4);
        if (type->genericChildren.at == NULL) {
            return Error(Nothing, charptr, "Failed to allocate memory");
        }
        type->genericChildren.capacity = 4;
        type->genericChildren.count = 0;
    }

    if (type->genericChildren.count >= type->genericChildren.capacity) {
        SolsType* tmp = realloc(type->genericChildren.at, type->genericChildren.capacity * 2 * sizeof(SolsType));
        if (tmp == NULL) {
            return Error(Nothing, charptr, "Failed to allocate memory");
        }
        type->genericChildren.capacity *= 2;
    }

    type->genericChildren.at[type->genericChildren.count] = ({
        ResultType(SolsType, charptr) _res = copySolsType(&field);
        if (_res.error) {
            return Error(Nothing, charptr, _res.as.error);
        }
        _res.as.success;
    });
    type->genericChildren.count++;

    return Success(Nothing, charptr, {});
}
