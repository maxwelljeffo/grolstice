#include "interpreter.h"
#include "parser.h"
#include "types.h"
#include "include/uthash.h"
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <dlfcn.h>
#endif
#include <stdarg.h>
#include <unistd.h>

int currentInstruction = 0;

bool isMainScopeGlobal = true;

bool listDeprecationWarning = true;

char* getFileContents(const char* filename);

[[noreturn]] void customError(GroundArg type, GroundArg what, GroundInstruction* where, int whereLine, int exitCode) {
    printf("Ground runtime error:\n  ErrorType: ");
    printGroundArg(&type);
    printf("\n  ErrorContext: ");
    printGroundArg(&what);
    printf("\n");
    if (where != NULL) {
        printf("  ErrorInstruction: ");
        printGroundInstruction(where);
        printf("\n");
    }
    if (whereLine > -1) {
        printf("  ErrorLine: %d\n", whereLine + 1);
    }
    exit(exitCode);
}

[[noreturn]] void runtimeError(GroundRuntimeError error, char* what, GroundInstruction* where, int whereLine) {
    printf("Ground runtime error:\n  ErrorType: ");
    switch (error) {
        case ARG_TYPE_MISMATCH: {
            printf("ArgTypeMismatch");
            break;
        }
        case TOO_FEW_ARGS: {
            printf("TooFewArgs");
            break;
        }
        case TOO_MANY_ARGS: {
            printf("TooManyArgs");
            break;
        }
        case UNKNOWN_LABEL: {
            printf("UnknownLabel");
            break;
        }
        case UNKNOWN_VARIABLE: {
            printf("UnknownVariable");
            break;
        }
        case LIST_ERROR: {
            printf("ListError");
            break;
        }
        case STRING_ERROR: {
            printf("StringError");
            break;
        }
        case MATH_ERROR: {
            printf("MathError");
            break;
        }
        case RETURN_TYPE_MISMATCH: {
            printf("ReturnTypeMismatch");
            break;
        }
        case PREMATURE_EOF: {
            printf("PrematureEof");
            break;
        }
        case INVALID_INSTRUCTION: {
            printf("InvalidInstruction");
            break;
        }
        default:
        case FIXME: {
            printf("FIXME (please report issue to https://chsp.au/ground/cground)");
        }
    }
    printf("\n");
    if (what != NULL) {
        printf("  ErrorContext: %s\n", what);
    }
    if (where != NULL) {
        printf("  ErrorInstruction: ");
        printGroundInstruction(where);
        printf("\n");
    }
    if (whereLine > -1) {
        printf("  ErrorLine: %d\n", whereLine + 1);
    }
    exit(1);
}

[[noreturn]] void throwError(GroundError* error) {
    printf("Uncaught Ground runtime error:\n  ErrorType: %s\n", error->type);
    if (error->what != NULL) {
        printf("  ErrorContext: %s\n", error->what);
    }
    if (error->where != NULL) {
        printf("  ErrorInstruction: ");
        printGroundInstruction(error->where);
        printf("\n");
    }
    if (error->hasLine) {
        printf("  ErrorLine: %zu\n", error->line + 1);
    }
    exit(1);
}

void segfaultHandle(int signal) {
    runtimeError(FIXME, "The Ground interpreter has crashed due to a segmentation fault. Please report this issue as soon as possible, with as much detail as possible.", NULL, currentInstruction);
}

GroundLabel* findLabel(GroundLabel* head, const char *id) {
    GroundLabel *item;
    HASH_FIND_STR(head, id, item);
    return item;
}

GroundCatch* findCatch(GroundCatch* head, const char *id) {
    GroundCatch *item;
    HASH_FIND_STR(head, id, item);
    return item;
}

void deleteLabel(GroundLabel** head, GroundLabel *item) {
    HASH_DEL(*head, item);
    free(item);
}

void addLabel(GroundLabel **head, const char *id, int data) {
    GroundLabel* label = findLabel(*head, id);
    if (label) {
        deleteLabel(head, label);
    }
    GroundLabel* item = malloc(sizeof(GroundLabel));
    snprintf(item->id, MAX_ID_LEN, "%s", id);
    item->lineNum = data;
    HASH_ADD_STR(*head, id, item);
}

GroundVariable* findVariable(GroundVariable* head, const char *id) {
    GroundVariable *item;
    HASH_FIND_STR(head, id, item);
    return item;
}

void deleteVariable(GroundVariable** head, GroundVariable *item) {
    if (item == NULL) {
        return;
    }
    if (item->freed) {
        return;
    }
    item->freed = true;
    if (strcmp(item->id, "self") != 0 && item->value.type == CUSTOM) {
        GroundObjectField* destructor = findField(*item->value.data.customVal, "destructor");
        if (destructor != NULL) {
            if (destructor->value.type == FUNCTION) {
                GroundScope scope = {
                    .labels = NULL,
                    .variables = malloc(sizeof(GroundVariable*)),
                    .catches = malloc(sizeof(GroundCatch*)),
                    .isMainScope = false
                };
                if (scope.variables == NULL) {
                    runtimeError(FIXME, "Failed to allocate memory for scope variables", NULL, -1);
                }
                *scope.variables = NULL;
                *scope.catches = NULL;
                addVariable(scope.variables, "self", item->value);
                GroundInstruction instruction = createGroundInstruction(CALLMETHOD);
                addArgToInstruction(&instruction, createRefGroundArg(DIRREF, "self"));
                addArgToInstruction(&instruction, createRefGroundArg(FNREF, "destructor"));
                addArgToInstruction(&instruction, createRefGroundArg(DIRREF, ""));
                interpretGroundInstruction(instruction, &scope);

                GroundVariable *var, *varTmp;
                HASH_ITER(hh, *scope.variables, var, varTmp) {
                    deleteVariable(scope.variables, var);
                }
                free(scope.variables);
                free(scope.catches);
            } else {
                runtimeError(ARG_TYPE_MISMATCH, "Custom type destructor must be a function", NULL, -1);
            }
        }
    }
    freeGroundValue(&item->value);
    HASH_DEL(*head, item);
    free(item);
}

void addVariable(GroundVariable **head, const char *id, GroundValue data) {
    GroundVariable* variable = findVariable(*head, id);
    if (variable) {
        deleteVariable(head, variable);
    }
    GroundVariable* item = malloc(sizeof(GroundVariable));
    snprintf(item->id, MAX_ID_LEN, "%s", id);
    item->value = copyGroundValue(&data);
    item->freed = false;
    HASH_ADD_STR(*head, id, item);
}

void addVariableString(GroundScope* scope, const char* id, const char* str) {
    GroundValue tempVal = createStringGroundValue(str);
    addVariable(scope->variables, id, tempVal);
    freeGroundValue(&tempVal);
}

GroundFunction* createGroundFunction() {
    GroundFunction* gf = malloc(sizeof(GroundFunction));
    gf->argSize = 0;
    gf->args = malloc(sizeof(GroundFunctionArgs));
    gf->program = createGroundProgram();
    gf->isNative = false;
    gf->nativeFn = NULL;
    return gf;
}

void addArgsToGroundFunction(GroundFunction* function, GroundValueType type, char* name) {
    GroundFunctionArgs arg;
    arg.type = type;
    arg.name = name;
    function->argSize ++;
    GroundFunctionArgs* ptr = realloc(function->args, function->argSize * sizeof(GroundFunctionArgs));
    if (ptr == NULL) {
        printf("Failed to allocate memory for arg of GroundFunction");
        function->argSize --;
        return;
    }
    function->args = ptr;
    function->args[function->argSize - 1] = arg;
};

GroundValueType stringToValueType(char* in) {
    if (in == NULL) {
        return ANY;
    }
    if (strcmp(in, "int") == 0) {
        return INT;
    }
    if (strcmp(in, "double") == 0) {
        return DOUBLE;
    }
    if (strcmp(in, "bool") == 0) {
        return BOOL;
    }
    if (strcmp(in, "string") == 0) {
        return STRING;
    }
    if (strcmp(in, "char") == 0) {
        return CHAR;
    }
    if (strcmp(in, "list") == 0) {
        return LIST;
    }
    if (strcmp(in, "function") == 0) {
        return FUNCTION;
    }
    if (strcmp(in, "struct") == 0) {
        return STRUCTVAL;
    }
    if (strcmp(in, "any") == 0) {
        return ANY;
    }
    return CUSTOM;
}

GroundDebugInstruction parseDebugInstruction(char* in) {
    GroundDebugInstruction gdi;
    size_t insize = strlen(in);
    size_t spacepos = -1;

    for (size_t i = 0; i < insize; i++) {
        if (in[i] == ' ') {
            spacepos = i;
            break;
        }
    }

    if (spacepos == (size_t) -1) {
        spacepos = insize;
    }

    char* instruction = malloc(spacepos + 1);
    if (!instruction) {
        gdi.type = UNKNOWN;
        gdi.arg = NULL;
        return gdi;
    }
    strncpy(instruction, in, spacepos);
    instruction[spacepos] = '\0';

    if (strcmp(instruction, "dump") == 0) {
        gdi.type = DUMP;
    } else if (strcmp(instruction, "inspect") == 0) {
        gdi.type = INSPECT;
    } else if (strcmp(instruction, "eval") == 0) {
        gdi.type = EVAL;
    } else if (strcmp(instruction, "continue") == 0) {
        gdi.type = CONTINUE;
    } else if (strcmp(instruction, "exit") == 0) {
        gdi.type = EXIT;
    } else if (strcmp(instruction, "step") == 0) {
        gdi.type = STEP;
    } else if (strcmp(instruction, "view") == 0) {
        gdi.type = VIEW;
    } else if (strcmp(instruction, "help") == 0) {
        gdi.type = HELP;
    } else {
        gdi.type = UNKNOWN;
    }

    size_t arglen = insize - spacepos;
    gdi.arg = malloc(arglen + 1);
    if (gdi.arg) {
        strcpy(gdi.arg, in + spacepos + 1);
    }

    free(instruction);
    return gdi;
}

void groundAddNativeFunction(GroundScope* scope, char* name, NativeGroundFunction fn, GroundValueType returnType, int argCount, ...) {
    GroundFunction* gf = createGroundFunction();
    gf->isNative = true;
    gf->nativeFn = fn;
    gf->returnType = returnType;

    va_list args;
    va_start(args, argCount);
    for(int i = 0; i < argCount; i++) {
        GroundValueType type = va_arg(args, GroundValueType);
        char* argName = va_arg(args, char*);
        addArgsToGroundFunction(gf, type, argName);
    }
    va_end(args);

    addVariable(scope->variables, name, createFunctionGroundValue(gf));
}

GroundFunction* parseFunction(GroundProgram* in, size_t errorOffset) {
    GroundFunction* function = createGroundFunction();
    for (size_t i = 0; i < in->size; i++) {
        if (in->instructions[i].args.length < 2) {
            function->returnType = NONE;
        } else {
            if (in->instructions[i].args.args[1].type != TYPEREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a TypeRef for arg 2", &in->instructions[i], errorOffset + i);
            }
            GroundArg* args = in->instructions[i].args.args;
            function->returnType = stringToValueType(args[1].value.refName);
            size_t length = in->instructions[i].args.length;
            for (size_t j = 2; j < length; j += 2) {
                if (args[j].type != TYPEREF) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a TypeRef", &in->instructions[i], errorOffset + i);
                }
                if (j + 1 >= length) {
                    runtimeError(TOO_FEW_ARGS, "Expecting a DirectRef after a TypeRef", &in->instructions[i], errorOffset + i);
                }
                if (args[j + 1].type != DIRREF) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef after a TypeRef", &in->instructions[i], errorOffset + i);
                }
                addArgsToGroundFunction(function, stringToValueType(args[j].value.refName), args[j + 1].value.refName);
            }
        }
        i++;
        while (i < in->size) {
            addInstructionToProgram(&function->program, in->instructions[i]);
            i++;
        }
        break;
    }
    return function;
}

GroundValue resolveInstructionVariables(GroundInstruction* in, GroundScope* scope) {
    for (size_t i = 0; i < in->args.length; i++) {
        if (in->args.args[i].type == VALREF) {
            GroundVariable* variable = findVariable(*scope->variables, in->args.args[i].value.refName);
            if (variable) {
                // If there is a duplicator, call it (except when returning and getting fields)
                if ((variable->value.type == CUSTOM && in->type != RETURN && in->type != GETFIELD)
                    && (in->type == SET  || in->type == SETFIELD ||
                        in->type == CALL || in->type == CALLMETHOD
                    )) {
                    GroundObject* obj = variable->value.data.customVal;
                    GroundObjectField* duplicator = findField(*obj, "duplicator");
                    if (duplicator != NULL) {
                        if (duplicator->value.type != FUNCTION) {
                            runtimeError(ARG_TYPE_MISMATCH, "duplicator is not a function", in, currentInstruction);
                        }
                        GroundInstruction gi = createGroundInstruction(CALLMETHOD);
                        addArgToInstruction(&gi, createRefGroundArg(DIRREF, in->args.args[i].value.refName));
                        addArgToInstruction(&gi, createRefGroundArg(FNREF, "duplicator"));
                        addArgToInstruction(&gi, createValueGroundArg(variable->value));
                        addArgToInstruction(&gi, createRefGroundArg(DIRREF, "__ground_tmp_duplicate"));
                        GroundValue gv = interpretGroundInstruction(gi, scope);
                        if (gv.type == ERROR) {
                            return gv;
                        }
                        GroundVariable* tmp = findVariable(*scope->variables, "__ground_tmp_duplicate");
                        if (tmp == NULL) {
                            runtimeError(FIXME, "Couldn't find temporary variable (this should never happen)", in, currentInstruction);
                        }
                        in->args.args[i].value.value = copyGroundValue(&tmp->value);
                        in->args.args[i].type = VALUE;
                        deleteVariable(scope->variables, tmp);
                        continue;
                    }
                }
                free(in->args.args[i].value.refName);
                in->args.args[i].value.value = copyGroundValue(&variable->value);
                in->args.args[i].type = VALUE;
            } else {
                runtimeError(UNKNOWN_VARIABLE, NULL, in, currentInstruction);
            }
        }
    }

    return createNoneGroundValue();
}

GroundStruct parseStruct(GroundProgram* in, GroundScope* scope, size_t errorOffset) {
    GroundStruct gstruct = createStruct();
    for (size_t i = 0; i < in->size; i++) {
        switch (in->instructions[i].type) {
            case SET: {
                GroundValue resolved = resolveInstructionVariables(&in->instructions[i], scope);
                if (resolved.type == ERROR) {
                    throwError(&resolved.data.errorVal);
                }
                if (in->instructions[i].args.length < 2) {
                    runtimeError(TOO_FEW_ARGS, "Expecting 2 args", &in->instructions[i], i + errorOffset);
                }
                if (in->instructions[i].args.length > 2) {
                    runtimeError(TOO_MANY_ARGS, "Expecting 2 args", &in->instructions[i], i + errorOffset);
                }
                if (in->instructions[i].args.args[0].type != DIRREF) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 1", &in->instructions[i], i + errorOffset);
                }
                if (in->instructions[i].args.args[1].type != VALUE) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 2", &in->instructions[i], i + errorOffset);
                }
                addFieldToStruct(&gstruct, in->instructions[i].args.args[0].value.refName, in->instructions[i].args.args[1].value.value);
                break;
            }
            case INIT: {
                if (in->instructions[i].args.length < 2) {
                    runtimeError(TOO_FEW_ARGS, "Expecting 2 args", &in->instructions[i], currentInstruction);
                }
                if (in->instructions[i].args.length > 2) {
                    runtimeError(TOO_MANY_ARGS, "Expecting 2 args", &in->instructions[i], currentInstruction);
                }
                if (in->instructions[i].args.args[0].type != DIRREF) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 1", &in->instructions[i], currentInstruction);
                }
                if (in->instructions[i].args.args[1].type != TYPEREF) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a TypeRef for arg 2", &in->instructions[i], currentInstruction);
                }

                GroundValue gv;

                switch (stringToValueType(in->instructions[i].args.args[1].value.refName)) {
                    case INT: {
                        gv = createIntGroundValue(0);
                        break;
                    }
                    case DOUBLE: {
                        gv = createDoubleGroundValue(0);
                        break;
                    }
                    case STRING: {
                        gv = createStringGroundValue("");
                        break;
                    }
                    case CHAR: {
                        gv = createCharGroundValue('\0');
                        break;
                    }
                    case BOOL: {
                        gv = createBoolGroundValue(false);
                        break;
                    }
                    case LIST: {
                        gv = createListGroundValue(createList());
                        break;
                    }
                    case FUNCTION: {
                        gv = createFunctionGroundValue(createGroundFunction());
                        break;
                    }
                    case STRUCTVAL: {
                        gv.type = STRUCTVAL;
                        gv.data.structVal = malloc(sizeof(GroundStruct));
                        *gv.data.structVal = createStruct();
                        break;
                    }
                    case CUSTOM: {
                        GroundVariable* var = findVariable(*scope->variables, in->instructions[i].args.args[1].value.refName);
                        if (var == NULL) {
                            runtimeError(UNKNOWN_VARIABLE, "Couldn't find the specified type", &in->instructions[i], currentInstruction);
                        }
                        if (var->value.type != STRUCTVAL) {
                            runtimeError(ARG_TYPE_MISMATCH, "TypeRef does not reference a struct", &in->instructions[i], currentInstruction);
                        }
                        GroundStruct* gstruct = var->value.data.structVal;
                        gv.type = CUSTOM;
                        gv.data.customVal = malloc(sizeof(GroundObject));
                        *gv.data.customVal = createObject(*gstruct);
                        gv.customType = gstruct;
                        break;
                    }
                    case NONE: {
                        gv.type = NONE;
                        break;
                    }
                    default: {
                        runtimeError(FIXME, "Reached should-be-impossible state", &in->instructions[i], currentInstruction);
                        break;
                    }
                }
                addFieldToStruct(&gstruct, in->instructions[i].args.args[0].value.refName, gv);

                break;
            }
            case FUN: {
                if (in->instructions[i].args.length < 1) {
                    runtimeError(TOO_FEW_ARGS, "Expecting 1 or more args", &in->instructions[i], i);
                }
                if (in->instructions[i].args.args[0].type != FNREF) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a FunctionRef for arg 1", &in->instructions[i], i);
                }
                char* name = malloc(strlen(in->instructions[i].args.args[0].value.refName) + 1);
                strcpy(name, in->instructions[i].args.args[0].value.refName);

                size_t counter = 1;
                GroundProgram gp = createGroundProgram();
                addInstructionToProgram(&gp, in->instructions[i]);
                size_t errorOffset = i;
                i++;
                while (counter > 0) {
                    if (i >= in->size) {
                        runtimeError(PREMATURE_EOF, "Reached end of scope before function definition ended", &in->instructions[i - 1], i - 1);
                    }
                    if (in->instructions[i].type == FUN) {
                        counter++;
                    }
                    if (in->instructions[i].type == ENDFUN) {
                        counter--;
                    }
                    addInstructionToProgram(&gp, in->instructions[i]);
                    i++;
                }
                i--;

                GroundFunction* function = parseFunction(&gp, errorOffset);
                function->startLine = i;
                function->closure = copyGroundScope(scope);
                GroundValue gv = createFunctionGroundValue(function);
                addFieldToStruct(&gstruct, name, gv);
                break;
            }
            case ENDSTRUCT: {
                break;
            }
            default: {
                runtimeError(INVALID_INSTRUCTION, "Unsupported instruction while inside struct", &in->instructions[i], errorOffset + i);
            }

        }
    }
    return gstruct;
}
GroundValue interpretGroundProgram(GroundProgram* in, GroundScope* inScope) {
    GroundLabel* labels = NULL;
    GroundVariable* variables = NULL;
    GroundCatch* catches = NULL;
    int instructionsToPause = -1;

    GroundScope scope;
    if (inScope != NULL) {
        scope = *inScope;
    } else {
        scope.labels = &labels;
        scope.variables = &variables;
        scope.catches = &catches;
    }
    scope.isMainScope = isMainScopeGlobal;
    isMainScopeGlobal = false;
    // Preprocess all labels
    for (size_t i = 0; i < in->size; i++) {
        if (in->instructions[i].type == CREATELABEL) {
            addLabel(scope.labels, in->instructions[i].args.args[0].value.refName, i);
        }
    }
    for (size_t i = 0; i < in->size; i++) {
        if (in->instructions[i].type == FUN) {
            if (in->instructions[i].args.length < 1) {
                runtimeError(TOO_FEW_ARGS, "Expecting 1 or more args", &in->instructions[i], i);
            }
            if (in->instructions[i].args.args[0].type != FNREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a FunctionRef for arg 1", &in->instructions[i], i);
            }
            char* name = malloc(strlen(in->instructions[i].args.args[0].value.refName) + 1);
            strcpy(name, in->instructions[i].args.args[0].value.refName);

            size_t counter = 1;
            GroundProgram gp = createGroundProgram();
            addInstructionToProgram(&gp, in->instructions[i]);
            size_t errorOffset = i;
            i++;
            while (counter > 0) {
                if (i >= in->size) {
                    runtimeError(PREMATURE_EOF, "Reached end of scope before function definition ended", &in->instructions[i - 1], i - 1);
                }
                if (in->instructions[i].type == FUN) {
                    counter++;
                }
                if (in->instructions[i].type == ENDFUN) {
                    counter--;
                }
                addInstructionToProgram(&gp, in->instructions[i]);
                i++;
            }
            i--;

            GroundFunction* function = parseFunction(&gp, errorOffset);
            function->startLine = i;
            function->closure = copyGroundScope(inScope);
            GroundValue gv = createFunctionGroundValue(function);

            addVariable(scope.variables, name, gv);
            // gp instructions are shallow copies shared with function->program; only free the array
            free(gp.instructions);
            free(name);
        }
        if (in->instructions[i].type == STRUCT) {
            if (in->instructions[i].args.length < 1) {
                runtimeError(TOO_FEW_ARGS, "Expecting 1 arg", &in->instructions[i], i);
            }
            if (in->instructions[i].args.length > 1) {
                runtimeError(TOO_MANY_ARGS, "Expecting 1 arg", &in->instructions[i], i);
            }
            if (in->instructions[i].args.args[0].type != TYPEREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expected arg 1 to be a typeref", &in->instructions[i], i);
            }
            char* name = malloc(strlen(in->instructions[i].args.args[0].value.refName) + 1);
            strcpy(name, in->instructions[i].args.args[0].value.refName);
            i++;

            size_t counter = 1;
            GroundProgram gp = createGroundProgram();
            size_t errorOffset = i;
            while (counter > 0) {
                if (i >= in->size) {
                    runtimeError(PREMATURE_EOF, "Reached end of scope before struct definition ended", &in->instructions[i - 1], i - 1);
                }
                if (in->instructions[i].type == STRUCT) {
                    counter++;
                }
                if (in->instructions[i].type == ENDSTRUCT) {
                    counter--;
                }

                GroundInstruction structInstruction = copyGroundInstruction(&in->instructions[i]);
                addInstructionToProgram(&gp, structInstruction);
                i++;
            }
            i--;

            GroundValue gv = {
                .type = STRUCTVAL,
                .data.structVal = malloc(sizeof(GroundStruct))
            };
            *gv.data.structVal = parseStruct(&gp, &scope, errorOffset);

            addVariable(scope.variables, name, gv);
            // addVariable deep-copies gv; free the original here
            freeGroundValue(&gv);
            // struct gp instructions are deep-copied via copyGroundInstruction; safe to fully free
            freeGroundProgram(&gp);
            free(name);
        }
        if (in->instructions[i].type == PAUSE || instructionsToPause == 0) {
            printf("Paused execution\n");
            printf("Previous instruction: ");
            if (i > 0) {
                printGroundInstruction(&in->instructions[i - 1]);
            }
            while (true) {
                printf("\nprompt> ");
                char buffer[256];
                if (fgets(buffer, sizeof(buffer), stdin) != NULL) {
                    buffer[strcspn(buffer, "\n")] = '\0';
                } else {
                    runtimeError(FIXME, "Failed to read input from console with fgets", NULL, -1);
                }
                GroundDebugInstruction gdi = parseDebugInstruction(buffer);

                bool shouldBreak = false;
                switch (gdi.type) {
                    case CONTINUE: {
                        shouldBreak = true;
                        break;
                    }
                    case EXIT: {
                        exit(0);
                        break;
                    }

                    case DUMP: {
                        if (scope.variables == NULL) {
                            printf("Can't access variables");
                            break;
                        }
                        if (*scope.variables == NULL) {
                            printf("Can't access variables");
                            break;
                        }
                        GroundVariable* entry;
                        GroundVariable* tmp;
                        GroundVariable* head = *scope.variables;
                        HASH_ITER(hh, head, entry, tmp) {
                            if (entry != NULL) {
                                printf("%s: ", entry->id);
                                printGroundValue(&entry->value);
                                printf("\n");
                            }
                        }
                        break;
                    }
                    case INSPECT: {
                        printf("%s: ", gdi.arg);
                        GroundVariable* var = findVariable(*scope.variables, gdi.arg);
                        if (var == NULL) {
                            printf("(nothing)");
                        } else {
                            printGroundValue(&var->value);
                        }
                        break;
                    }
                    case EVAL: {
                        GroundProgram program = parseFile(gdi.arg);
                        interpretGroundProgram(&program, &scope);
                        freeGroundProgram(&program);
                        break;
                    }
                    case STEP: {
                        if (gdi.arg != NULL && strlen(gdi.arg) > 0) {
                            instructionsToPause = atoi(gdi.arg);
                        } else {
                            instructionsToPause = 1;
                        }
                        instructionsToPause++;
                        shouldBreak = true;
                        break;
                    }
                    case VIEW: {
                        break;
                    }
                    case HELP: {
                        printf("Ground Debugger Help\n");
                        printf("Didn't mean to end up here? Type \"continue\" to escape this prompt.\n");
                        printf("Commands:\n");
                        printf("    continue: Continue execution of the program\n");
                        printf("    exit: Stop execution early\n");
                        printf("    dump: Shows all variables and their contents\n");
                        printf("    inspect (variable): Shows the contents of a variable\n");
                        printf("    eval (code): Runs Ground code in the current scope\n");
                        printf("    help: Shows this help message");
                        break;
                    }
                    case UNKNOWN: {
                        printf("Unknown instruction (type \"help\" for help)");
                        break;
                    }
                }
                if (shouldBreak) {
                    break;
                }
            }
            if (in->instructions[i].type == PAUSE) {
                continue;
            }
        }
        instructionsToPause --;
        int ci = currentInstruction;
        GroundValue gv = interpretGroundInstruction(in->instructions[i], &scope);
        if (gv.type == ERROR) {
            GroundCatch* catch = findCatch(*scope.catches, gv.data.errorVal.type);
            if (catch != NULL) {
                currentInstruction = catch->label->lineNum;
            } else {
                if (scope.isMainScope) {
                    throwError(&gv.data.errorVal);
                } else {
                    return gv;
                }
            }
        } else if (gv.type != NONE) {
            return gv;
        }
        if (ci != currentInstruction) {
            i = currentInstruction;
        }
        currentInstruction++;
    }
    return createNoneGroundValue();
}

GroundValue interpretGroundInstruction(GroundInstruction inst, GroundScope* scope) {
    GroundInstruction copied_inst = copyGroundInstruction(&inst);
    GroundInstruction* in = &copied_inst;

    GroundValue resolved = resolveInstructionVariables(in, scope);
    if (resolved.type == ERROR) {
        freeGroundInstruction(in);
        return resolved;
    }

    switch (in->type) {
            // We can safely ignore these instructions, as they have been preprocessed
            case FUN:
            case ENDFUN:
            case STRUCT:
            case ENDSTRUCT:
            case CREATELABEL: {
            break;
        }

        /*
         * CONTROL FLOW
         * These instructions are for controlling how the program is executed.
         * Instructions:
         *    if, jump, end
         */
        case IF: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 arguments", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 arguments", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE || in->args.args[0].value.value.type != BOOL) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a bool for arg 0", in, currentInstruction);
            }
            if (in->args.args[1].type != LINEREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a LineRef for arg 1", in, currentInstruction);
            }

            if (in->args.args[0].value.value.data.boolVal) {
                GroundLabel* label = findLabel(*scope->labels, in->args.args[1].value.refName);
                if (label) {
                    currentInstruction = label->lineNum;
                } else {
                    runtimeError(UNKNOWN_LABEL, NULL, in, currentInstruction);
                }
            }
            break;
        }
        case JUMP: {
            if (in->args.length < 1) {
                runtimeError(TOO_FEW_ARGS, "Expecting 1 argument", in, currentInstruction);
            }
            if (in->args.length > 1) {
                runtimeError(TOO_MANY_ARGS, "Expecting 1 argument", in, currentInstruction);
            }
            if (in->args.args[0].type != LINEREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a LineRef for arg 1", in, currentInstruction);
            }

            GroundLabel* label = findLabel(*scope->labels, in->args.args[0].value.refName);
            if (label) {
                currentInstruction = label->lineNum;
            } else {
                runtimeError(UNKNOWN_LABEL, NULL, in, currentInstruction);
            }
            break;
        }
        case END: {
            if (in->args.length < 1 || in->args.args[0].type != VALUE || in->args.args[0].value.value.type != INT) {
                exit(0);
            } else {
                exit(in->args.args[0].value.value.data.intVal);
            }
            break;
        }

        /*
         * I/O
         * These instructions take information from the user, and print it out.
         * Instructions:
         *    print, println, input
         */
        case PRINT: {
            if (in->args.length < 1) {
                runtimeError(TOO_FEW_ARGS, "Expecting 1 or more args", in, currentInstruction);
            }
            for (size_t i = 0; i < in->args.length; i++) {
                if (i != 0) printf(" ");
                printGroundArg(&in->args.args[i]);
            }
            break;
        }
        case PRINTLN: {
            if (in->args.length < 1) {
                runtimeError(TOO_FEW_ARGS, "Expecting 1 or more args", in, currentInstruction);
            }
            for (size_t i = 0; i < in->args.length; i++) {
                if (i != 0) printf(" ");
                printGroundArg(&in->args.args[i]);
            }
            printf("\n");
            break;
        }
        case INPUT: {
            if (in->args.length < 1) {
                runtimeError(TOO_FEW_ARGS, "Expecting 1 arg", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 1", in, currentInstruction);
            }
            char buffer[256];
            if (fgets(buffer, sizeof(buffer), stdin) != NULL) {
                buffer[strcspn(buffer, "\n")] = '\0';
                addVariableString(scope, in->args.args[0].value.refName, buffer);
            } else {
                runtimeError(FIXME, "Failed to read input from console with fgets", in, currentInstruction);
            }
            break;
        }
        case ERRORCMD: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            } else if (in->args.length > 3) {
                runtimeError(TOO_MANY_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[2].value.value.type != INT ) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an int for arg 2", in, currentInstruction);
            }

            customError(in->args.args[0], in->args.args[1], in, currentInstruction, in->args.args[2].value.value.data.intVal);
            break;
        }
        /*
         * VARIABLES AND LISTS
         * These instructions are for initializing variables and lists.
         * Instructions:
         *    set, gettype, exists, setlist, setlistat, getlistat, getlistsize, listappend
         */
        case SET: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 2", in, currentInstruction);
            }

            addVariable(scope->variables, in->args.args[0].value.refName, in->args.args[1].value.value);
            break;
        }
        case GETTYPE: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 2", in, currentInstruction);
            }

            switch (in->args.args[0].value.value.type) {
                case INT: {
                    addVariableString(scope, in->args.args[1].value.refName, "int");
                    break;
                }
                case DOUBLE: {
                    addVariableString(scope, in->args.args[1].value.refName, "double");
                    break;
                }
                case STRING: {
                    addVariableString(scope, in->args.args[1].value.refName, "string");
                    break;
                }
                case CHAR: {
                    addVariableString(scope, in->args.args[1].value.refName, "char");
                    break;
                }
                case BOOL: {
                    addVariableString(scope, in->args.args[1].value.refName, "bool");
                    break;
                }
                case LIST: {
                    addVariableString(scope, in->args.args[1].value.refName, "list");
                    break;
                }
                case CUSTOM: {
                    addVariableString(scope, in->args.args[1].value.refName, "custom");
                    break;
                }
                case FUNCTION: {
                    addVariableString(scope, in->args.args[1].value.refName, "function");
                    break;
                }
                case STRUCTVAL: {
                    addVariableString(scope, in->args.args[1].value.refName, "struct");
                    break;
                }
                case ANY: {
                    addVariableString(scope, in->args.args[1].value.refName, "any");
                    break;
                }
                case NONE: {
                    addVariableString(scope, in->args.args[1].value.refName, "none");
                    break;
                }
                case ERROR: {
                    addVariableString(scope, in->args.args[1].value.refName, "error");
                    break;
                }
            }

            break;
        }
        case EXISTS: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 1", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 2", in, currentInstruction);
            }

            if (findVariable(*scope->variables, in->args.args[0].value.refName)) {
                addVariable(scope->variables, in->args.args[1].value.refName, createBoolGroundValue(true));
            } else {
                addVariable(scope->variables, in->args.args[1].value.refName, createBoolGroundValue(false));
            }
            break;
        }
        case SETLIST: {
            if (listDeprecationWarning) {
                printf("Lists are deprecated, please migrate to using the \"collections\" library soon.\n");
                listDeprecationWarning = false;
            }
            if (in->args.length < 1) {
                runtimeError(TOO_FEW_ARGS, "Expecting 1 arg", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 1", in, currentInstruction);
            }
            List newList = createList();
            for (size_t i = 1; i < in->args.length; i++) {
                if (in->args.args[i].type != VALUE) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for all args after arg 1", in, currentInstruction);
                }
                appendToList(&newList, copyGroundValue(&in->args.args[i].value.value));
            }
            GroundValue listVal = createListGroundValue(newList);
            addVariable(scope->variables, in->args.args[0].value.refName, listVal);
            freeGroundValue(&listVal);
            break;
        }
        case SETLISTAT: {
            if (listDeprecationWarning) {
                printf("Lists are deprecated, please migrate to using the \"collections\" library soon.\n");
                listDeprecationWarning = false;
            }
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to a List for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE && in->args.args[1].value.value.type != INT) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int value for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 3", in, currentInstruction);
            }
            GroundVariable* var = findVariable(*scope->variables, in->args.args[0].value.refName);
            if (var == NULL) {
                runtimeError(UNKNOWN_VARIABLE, NULL, in, currentInstruction);
            }
            GroundValue* value = &var->value;
            if (value == NULL) {
                runtimeError(FIXME, NULL, in, currentInstruction);
            }
            if (value->type != LIST) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to a List for arg 1", in, currentInstruction);
            }
            ListAccessStatus status = setListAt(&value->data.listVal, in->args.args[1].value.value.data.intVal, copyGroundValue(&in->args.args[2].value.value));
            switch (status) {
                case LIST_OKAY:
                    break;
                case LIST_OUT_OF_BOUNDS:
                    runtimeError(LIST_ERROR, "Out of bounds index", in, currentInstruction);
                case LIST_FIXME:
                default:
                    runtimeError(FIXME, "List related error", in, currentInstruction);
            }
            break;
        }
        case GETLISTAT: {
            if (listDeprecationWarning) {
                printf("Lists are deprecated, please migrate to using the \"collections\" library soon.\n");
                listDeprecationWarning = false;
            }
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to a List for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE && in->args.args[1].value.value.type != INT) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an integer value for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to a List for arg 3", in, currentInstruction);
            }
            GroundVariable* var = findVariable(*scope->variables, in->args.args[0].value.refName);
            if (var == NULL) {
                runtimeError(UNKNOWN_VARIABLE, NULL, in, currentInstruction);
            }
            GroundValue* value = &var->value;
            if (value == NULL) {
                runtimeError(FIXME, NULL, in, currentInstruction);
            }
            if (value->type != LIST) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to a List for arg 1", in, currentInstruction);
            }
            ListAccess status = getListAt(&value->data.listVal, in->args.args[1].value.value.data.intVal);
            switch (status.status) {
                case LIST_OKAY: {
                    addVariable(scope->variables, in->args.args[2].value.refName, *status.value);
                    break;
                }
                case LIST_OUT_OF_BOUNDS:
                    runtimeError(LIST_ERROR, "Out of bounds index", in, currentInstruction);
                case LIST_FIXME:
                default:
                    runtimeError(FIXME, "List related error", in, currentInstruction);
            }
            break;
        }
        case GETLISTSIZE: {
            if (listDeprecationWarning) {
                printf("Lists are deprecated, please migrate to using the \"collections\" library soon.\n");
                listDeprecationWarning = false;
            }
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to a List for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 2", in, currentInstruction);
            }
            GroundVariable* var = findVariable(*scope->variables, in->args.args[0].value.refName);
            if (var == NULL) {
                runtimeError(UNKNOWN_VARIABLE, NULL, in, currentInstruction);
            }
            GroundValue* value = &var->value;
            if (value == NULL) {
                runtimeError(FIXME, NULL, in, currentInstruction);
            }
            if (value->type != LIST) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to a List for arg 1", in, currentInstruction);
            }
            addVariable(scope->variables, in->args.args[1].value.refName, createIntGroundValue(value->data.listVal.size));
            break;
        }
        case LISTAPPEND: {
            if (listDeprecationWarning) {
                printf("Lists are deprecated, please migrate to using the \"collections\" library soon.\n");
                listDeprecationWarning = false;
            }
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to a List for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 2", in, currentInstruction);
            }
            GroundVariable* var = findVariable(*scope->variables, in->args.args[0].value.refName);
            if (var == NULL) {
                runtimeError(UNKNOWN_VARIABLE, NULL, in, currentInstruction);
            }
            GroundValue* value = &var->value;
            if (value == NULL) {
                runtimeError(FIXME, NULL, in, currentInstruction);
            }
            if (value->type != LIST) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to a List for arg 1", in, currentInstruction);
            }
            appendToList(&value->data.listVal, copyGroundValue(&in->args.args[1].value.value));
            break;
        }

        case STOI: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE || in->args.args[0].value.value.type != STRING) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a String for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 2", in, currentInstruction);
            }
            addVariable(scope->variables, in->args.args[1].value.refName, createIntGroundValue(atoll(in->args.args[0].value.value.data.stringVal)));
            break;
        }
        case STOD: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE || in->args.args[0].value.value.type != STRING) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a String for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 2", in, currentInstruction);
            }
            addVariable(scope->variables, in->args.args[1].value.refName, createDoubleGroundValue(atof(in->args.args[0].value.value.data.stringVal)));
            break;
        }
        case ITOC: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE || in->args.args[0].value.value.type != INT) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 2", in, currentInstruction);
            }
            addVariable(scope->variables, in->args.args[1].value.refName, createCharGroundValue((char)in->args.args[0].value.value.data.intVal));
            break;
        }
        case CTOI: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE || in->args.args[0].value.value.type != CHAR) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Char for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 2", in, currentInstruction);
            }
            addVariable(scope->variables, in->args.args[1].value.refName, createIntGroundValue((int)in->args.args[0].value.value.data.charVal));
            break;
        }
        case TOSTRING: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 2", in, currentInstruction);
            }
            GroundValue* value = &in->args.args[0].value.value;
            char buf[256];
            switch (value->type) {
                case INT: {
                    snprintf(buf, sizeof(buf), "%" PRId64, value->data.intVal);
                    break;
                }
                case DOUBLE: {
                    snprintf(buf, sizeof(buf), "%f", value->data.doubleVal);
                    break;
                }
                case STRING: {
                    snprintf(buf, sizeof(buf), "%s", value->data.stringVal);
                    break;
                }
                case CHAR: {
                    buf[0] = value->data.charVal;
                    buf[1] = '\0';
                    break;
                }
                case BOOL: {
                    if (value->data.boolVal) {
                        snprintf(buf, sizeof(buf), "true");
                    } else {
                        snprintf(buf, sizeof(buf), "false");
                    }
                    break;
                }
                case LIST: {
                    snprintf(buf, sizeof(buf), "<list>");
                    break;
                }
                case FUNCTION: {
                    snprintf(buf, sizeof(buf), "<function>");
                    break;
                }
                case CUSTOM: {
                    snprintf(buf, sizeof(buf), "<custom>");
                    break;
                }
                case NONE:
                default: {
                    snprintf(buf, sizeof(buf), "<default>");
                    break;

                }
            }
            addVariableString(scope, in->args.args[1].value.refName, buf);

            break;
        }

        /*
         * MATHS
         * These instructions allow running mathematical operations on values.
         * Instructions:
         *    add, subtract, multiply, divide
         */
        case ADD: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.length > 3) {
                runtimeError(TOO_MANY_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 3", in, currentInstruction);
            }

            GroundValue* left = &in->args.args[0].value.value;
            GroundValue* right = &in->args.args[1].value.value;

            if (left->type == STRING) {
                if (right->type != STRING) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a String for arg 2", in, currentInstruction);
                }
                char* newString = malloc(strlen(left->data.stringVal) + strlen(right->data.stringVal) + 1);
                strcpy(newString, left->data.stringVal);
                strcat(newString, right->data.stringVal);

                addVariableString(scope, in->args.args[2].value.refName, newString);
                free(newString);
            }
            else if (left->type == INT || left->type == DOUBLE) {
                if (right->type != INT && right->type != DOUBLE) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int or Double for arg 2", in, currentInstruction);
                }

                if (left->type == DOUBLE || right->type == DOUBLE) {
                    double result = 0;

                    if (left->type == INT) {
                        result += left->data.intVal;
                    } else if (left->type == DOUBLE) {
                        result += left->data.doubleVal;
                    }

                    if (right->type == INT) {
                        result += right->data.intVal;
                    } else if (right->type == DOUBLE) {
                        result += right->data.doubleVal;
                    }

                    addVariable(scope->variables, in->args.args[2].value.refName, createDoubleGroundValue(result));
                } else {
                    int64_t result = left->data.intVal + right->data.intVal;
                    addVariable(scope->variables, in->args.args[2].value.refName, createIntGroundValue(result));
                }
            } else {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int, Double, or String for arg 1", in, currentInstruction);
            }
            break;
        }
        case SUBTRACT: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.length > 3) {
                runtimeError(TOO_MANY_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 3", in, currentInstruction);
            }

            GroundValue* left = &in->args.args[0].value.value;
            GroundValue* right = &in->args.args[1].value.value;

            if (left->type == INT || left->type == DOUBLE) {
                if (right->type != INT && right->type != DOUBLE) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int or Double for arg 2", in, currentInstruction);
                }

                if (left->type == DOUBLE || right->type == DOUBLE) {
                    double result = 0;

                    if (left->type == INT) {
                        result = left->data.intVal;
                    } else if (left->type == DOUBLE) {
                        result = left->data.doubleVal;
                    }

                    if (right->type == INT) {
                        result -= right->data.intVal;
                    } else if (right->type == DOUBLE) {
                        result -= right->data.doubleVal;
                    }

                    addVariable(scope->variables, in->args.args[2].value.refName, createDoubleGroundValue(result));
                } else {
                    int64_t result = left->data.intVal - right->data.intVal;
                    addVariable(scope->variables, in->args.args[2].value.refName, createIntGroundValue(result));
                }
            } else {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int or Double for arg 1", in, currentInstruction);
            }
            break;
        }
        case MULTIPLY: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.length > 3) {
                runtimeError(TOO_MANY_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 3", in, currentInstruction);
            }

            GroundValue* left = &in->args.args[0].value.value;
            GroundValue* right = &in->args.args[1].value.value;

            if (left->type == INT || left->type == DOUBLE) {
                if (right->type != INT && right->type != DOUBLE) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int or Double for arg 2", in, currentInstruction);
                }

                if (left->type == DOUBLE || right->type == DOUBLE) {
                    double result = 1.0;

                    if (left->type == INT) {
                        result *= left->data.intVal;
                    } else if (left->type == DOUBLE) {
                        result += left->data.doubleVal;
                    }

                    if (right->type == INT) {
                        result *= right->data.intVal;
                    } else if (right->type == DOUBLE) {
                        result += right->data.doubleVal;
                    }

                    addVariable(scope->variables, in->args.args[2].value.refName, createDoubleGroundValue(result));
                } else {
                    int64_t result = left->data.intVal * right->data.intVal;
                    addVariable(scope->variables, in->args.args[2].value.refName, createIntGroundValue(result));
                }
            } else {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int or Double for arg 1", in, currentInstruction);
            }
            break;
        }
        case DIVIDE: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.length > 3) {
                runtimeError(TOO_MANY_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 3", in, currentInstruction);
            }

            GroundValue* left = &in->args.args[0].value.value;
            GroundValue* right = &in->args.args[1].value.value;

            if (left->type == INT || left->type == DOUBLE) {
                if (right->type != INT && right->type != DOUBLE) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int or Double for arg 2", in, currentInstruction);
                }

                if (right->type == INT && right->data.intVal == 0) {
                    runtimeError(MATH_ERROR, "Division by zero", in, currentInstruction);
                }

                if (left->type == DOUBLE || right->type == DOUBLE) {
                    double result = 0;

                    if (left->type == INT) {
                        result = left->data.intVal;
                    } else if (left->type == DOUBLE) {
                        result = left->data.doubleVal;
                    }

                    if (right->type == INT) {
                        result /= right->data.intVal;
                    } else if (right->type == DOUBLE) {
                        result /= right->data.doubleVal;
                    }

                    addVariable(scope->variables, in->args.args[2].value.refName, createDoubleGroundValue(result));
                } else {
                    int64_t result = left->data.intVal / right->data.intVal;
                    addVariable(scope->variables, in->args.args[2].value.refName, createIntGroundValue(result));
                }
            } else {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int or Double for arg 1", in, currentInstruction);
            }
            break;
        }
        case OR: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting at least 2 args", in, currentInstruction);
            }
            for (size_t i = 0; i < in->args.length - 1; i++) {
                if (in->args.args[i].type != VALUE) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a value for all args except last", in, currentInstruction);
                }
                if (in->args.args[i].value.value.type != INT) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting an int for all args except last", in, currentInstruction);
                }
            }
            if (in->args.args[in->args.length-1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a direct reference for last argument", in, currentInstruction);
            }

            int64_t result = 0;
            for (size_t i = 0; i < in->args.length - 1; i++) {
                result |= in->args.args[i].value.value.data.intVal;
            }
            addVariable(scope->variables, in->args.args[in->args.length-1].value.refName, createIntGroundValue(result));
            break;
        }

        /*
         * STRING OPERATIONS
         * Allows easier manipulation of strings.
         * Instructions:
         *    getstrcharat, getstrsize
        */
        case GETSTRCHARAT: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.length > 3) {
                runtimeError(TOO_MANY_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE && in->args.args[0].value.value.type != STRING) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a String for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE && in->args.args[1].value.value.type != INT) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 3", in, currentInstruction);
            }
            char* str = in->args.args[0].value.value.data.stringVal;
            size_t idx = in->args.args[1].value.value.data.intVal;
            if (idx < strlen(str)) {
                addVariable(scope->variables, in->args.args[2].value.refName, createCharGroundValue(str[idx]));
            } else {
                runtimeError(STRING_ERROR, "Out of bounds index", in, currentInstruction);
            }
            break;
        }
        case GETSTRSIZE: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE && in->args.args[0].value.value.type != STRING) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a String for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 2", in, currentInstruction);
            }
            addVariable(scope->variables, in->args.args[1].value.refName, createIntGroundValue(strlen(in->args.args[0].value.value.data.stringVal)));
            break;
        }

        /*
         * COMPARISONS
         * Allows comparing values.
         * Instructions:
         *    equal, inequal, not, greater, lesser
         */
        case EQUAL: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.length > 3) {
                runtimeError(TOO_MANY_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 3", in, currentInstruction);
            }

            GroundValue* left = &in->args.args[0].value.value;
            GroundValue* right = &in->args.args[1].value.value;

            if (left->type != right->type) {
                if (left->type == INT && right->type == DOUBLE) {
                    bool cond = (left->data.intVal == right->data.doubleVal);
                    addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                } else if (left->type == DOUBLE && right->type == INT) {
                    bool cond = (left->data.doubleVal == right->data.intVal);
                    addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                } else {
                    addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(false));
                }
            } else {
                switch (left->type) {
                    case INT: {
                        bool cond = (left->data.intVal == right->data.intVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    case DOUBLE: {
                        bool cond = (left->data.doubleVal == right->data.doubleVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    case STRING: {
                        bool cond = (strcmp(left->data.stringVal, right->data.stringVal) == 0);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    case CHAR: {
                        bool cond = (left->data.charVal == right->data.charVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    case BOOL: {
                        bool cond = (left->data.boolVal == right->data.boolVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    default: {
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(false));
                        break;
                    }
                }
            }
            break;
        }
        case INEQUAL: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.length > 3) {
                runtimeError(TOO_MANY_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 3", in, currentInstruction);
            }

            GroundValue* left = &in->args.args[0].value.value;
            GroundValue* right = &in->args.args[1].value.value;

            if (left->type != right->type) {
                if (left->type == INT && right->type == DOUBLE) {
                    bool cond = (left->data.intVal != right->data.doubleVal);
                    addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                } else if (left->type == DOUBLE && right->type == INT) {
                    bool cond = (left->data.doubleVal != right->data.intVal);
                    addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                } else {
                    addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(false));
                }
            } else {
                switch (left->type) {
                    case INT: {
                        bool cond = (left->data.intVal != right->data.intVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    case DOUBLE: {
                        bool cond = (left->data.doubleVal != right->data.doubleVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    case STRING: {
                        bool cond = (strcmp(left->data.stringVal, right->data.stringVal) != 0);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    case CHAR: {
                        bool cond = (left->data.charVal != right->data.charVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    case BOOL: {
                        bool cond = (left->data.boolVal != right->data.boolVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    default: {
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(true));
                        break;
                    }
                }
            }
            break;
        }
        case NOT: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE && in->args.args[0].value.value.type != BOOL) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Bool for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 2", in, currentInstruction);
            }

            bool condition = !in->args.args[0].value.value.data.boolVal;

            addVariable(scope->variables, in->args.args[1].value.refName, createBoolGroundValue(condition));
            break;
        }
        case GREATER: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.length > 3) {
                runtimeError(TOO_MANY_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 3", in, currentInstruction);
            }

            GroundValue* left = &in->args.args[0].value.value;
            GroundValue* right = &in->args.args[1].value.value;

            if (left->type != INT && left->type != DOUBLE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int or Double for arg 1", in, currentInstruction);
            } else if (right->type != INT && right->type != DOUBLE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int or Double for arg 2", in, currentInstruction);
            }

            if (left->type != right->type) {
                if (left->type == INT && right->type == DOUBLE) {
                    bool cond = (left->data.intVal > right->data.doubleVal);
                    addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                } else if (left->type == DOUBLE && right->type == INT) {
                    bool cond = (left->data.doubleVal > right->data.intVal);
                    addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                } else {
                    runtimeError(FIXME, "Uncaught invalid type", in, currentInstruction);
                }
            } else {
                switch (left->type) {
                    case INT: {
                        bool cond = (left->data.intVal > right->data.intVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    case DOUBLE: {
                        bool cond = (left->data.doubleVal > right->data.doubleVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    default: {
                        runtimeError(FIXME, "Uncaught invalid type", in, currentInstruction);
                        break;
                    }
                }
            }
            break;
        }
        case LESSER: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.length > 3) {
                runtimeError(TOO_MANY_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 3", in, currentInstruction);
            }

            GroundValue* left = &in->args.args[0].value.value;
            GroundValue* right = &in->args.args[1].value.value;

            if (left->type != INT && left->type != DOUBLE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int or Double for arg 1", in, currentInstruction);
            } else if (right->type != INT && right->type != DOUBLE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Int or Double for arg 2", in, currentInstruction);
            }

            if (left->type != right->type) {
                if (left->type == INT && right->type == DOUBLE) {
                    bool cond = (left->data.intVal < right->data.doubleVal);
                    addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                } else if (left->type == DOUBLE && right->type == INT) {
                    bool cond = (left->data.doubleVal < right->data.intVal);
                    addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                } else {
                    runtimeError(FIXME, "Uncaught invalid type", in, currentInstruction);
                }
            } else {
                switch (left->type) {
                    case INT: {
                        bool cond = (left->data.intVal < right->data.intVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    case DOUBLE: {
                        bool cond = (left->data.doubleVal < right->data.doubleVal);
                        addVariable(scope->variables, in->args.args[2].value.refName, createBoolGroundValue(cond));
                        break;
                    }
                    default: {
                        runtimeError(FIXME, "Uncaught invalid type", in, currentInstruction);
                        break;
                    }
                }
            }
            break;
        }
        /*
        * FUNCTIONS
        * Allows execution of functions in Ground.
        * Instructions:
        *     fun, return, endfun, pusharg, call
        */
        case RETURN: {
            if (in->args.length < 1) {
                runtimeError(TOO_FEW_ARGS, "Expecting 1 arg", in, currentInstruction);
            }
            if (in->args.length > 1) {
                runtimeError(TOO_MANY_ARGS, "Expecting 1 arg", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for arg 1", in, currentInstruction);
            }
            return in->args.args[0].value.value;
        }
        case CALL: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 or more args", in, currentInstruction);
            }
            if (in->args.args[0].type != FNREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a FunctionRef for arg 1", in, currentInstruction);
            }
            if (in->args.args[in->args.length - 1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef as the last arg", in, currentInstruction);
            }
            GroundVariable* var = findVariable(*scope->variables, in->args.args[0].value.refName);
            if (var == NULL) {
                runtimeError(UNKNOWN_VARIABLE, "Function not found", in, currentInstruction);
            }
            GroundValue* value = &var->value;
            if (value->type != FUNCTION) {
                runtimeError(UNKNOWN_VARIABLE, "Provided reference does not reference a function", in, currentInstruction);
            }
            GroundFunction* function = value->data.fnVal;
            if (function->argSize < in->args.length - 2) {
                runtimeError(TOO_FEW_ARGS, "Incorrect amount of arguments provided for function", in, currentInstruction);
            }
            if (function->argSize > in->args.length - 2) {
                runtimeError(TOO_MANY_ARGS, "Incorrect amount of arguments provided for function", in, currentInstruction);
            }

            if (function->isNative) {
                List argsList = createList();
                for (size_t i = 0; i < function->argSize; i++) {
                    if (in->args.args[i + 1].type != VALUE) {
                        runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value", in, currentInstruction);
                    }
                    if (function->nativeFn) {
                        if (function->args[i].type != ANY && in->args.args[i + 1].value.value.type != function->args[i].type) {
                            runtimeError(ARG_TYPE_MISMATCH, "Mismatched function argument types", in, currentInstruction);
                        }
                    } else {
                        if (function->args[i].type != ANY && !checkFnTypes(&in->args.args[i + 1].value.value, &function->args[i])) {
                            runtimeError(ARG_TYPE_MISMATCH, "Mismatched function argument types", in, currentInstruction);
                        }
                    }
                    appendToList(&argsList, in->args.args[i + 1].value.value);
                }

                if (function->nativeFn) {
                    GroundValue returnValue = function->nativeFn(scope, argsList);
                    if (returnValue.type == ERROR) {
                        returnValue.data.errorVal.line = currentInstruction;
                        returnValue.data.errorVal.hasLine = true;
                        returnValue.data.errorVal.where = in;
                        return returnValue;
                    }
                    if (returnValue.type != ANY && returnValue.type != function->returnType) {
                         runtimeError(RETURN_TYPE_MISMATCH, "Unexpected return value type from native function", in, currentInstruction);
                    }
                    addVariable(scope->variables, in->args.args[in->args.length - 1].value.refName, returnValue);
                    freeGroundValue(&returnValue);
                }
                free(argsList.values);
            } else {
                GroundScope newScope = copyGroundScope(&function->closure);
                for (size_t i = 0; i < function->argSize; i++) {
                    if (in->args.args[i + 1].type != VALUE) {
                        runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value", in, currentInstruction);
                    }
                    if (function->args[i].type != ANY && !checkFnTypes(&in->args.args[i + 1].value.value, &function->args[i])) {
                        runtimeError(ARG_TYPE_MISMATCH, "Mismatched function argument types", in, currentInstruction);
                    }
                    addVariable(newScope.variables, function->args[i].name, in->args.args[i + 1].value.value);
                }
                size_t currentCurrentInstruction = currentInstruction;
                currentInstruction = function->startLine;
                GroundValue returnValue = interpretGroundProgram(&function->program, &newScope);
                if (returnValue.type == ERROR) {
                    return returnValue;
                }
                if (function->returnType != ANY && returnValue.type != function->returnType) {
                    runtimeError(RETURN_TYPE_MISMATCH, "Unexpected return value type from function", in, currentInstruction);
                }

                GroundVariable* var, *tmp;

                HASH_ITER(hh, *newScope.variables, var, tmp) {
                    deleteVariable(newScope.variables, var);
                }
                free(newScope.variables);
                free(newScope.labels);
                free(newScope.catches);

                addVariable(scope->variables, in->args.args[in->args.length - 1].value.refName, returnValue);
                freeGroundValue(&returnValue);
                currentInstruction = currentCurrentInstruction;
            }
            break;
        }
        case CALLMETHOD: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 or more args", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to an object for arg 1", in, currentInstruction);
            }
            if (in->args.args[in->args.length - 1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef as the last arg", in, currentInstruction);
            }

            GroundVariable* objvar = findVariable(*scope->variables, in->args.args[0].value.refName);
            if (objvar == NULL) {
                runtimeError(UNKNOWN_VARIABLE, "Object not found", in, currentInstruction);
            }
            GroundValue* obj = &objvar->value;
            if (obj->type != CUSTOM) {
                runtimeError(UNKNOWN_VARIABLE, "Provided reference does not reference an object", in, currentInstruction);
            }

            GroundObjectField* fnvar = findField(*obj->data.customVal, in->args.args[1].value.refName);
            if (fnvar == NULL) {
                runtimeError(UNKNOWN_VARIABLE, "Method not found inside specified object", in, currentInstruction);
            }

            size_t fnRefPos = 0;
            if (in->args.args[1].type == FNREF) {
                if (fnvar == NULL) {
                    runtimeError(FIXME, "fnvar is null (this should not happen)", in, currentInstruction);
                }
                if (fnvar->value.type != FUNCTION) {
                    runtimeError(ARG_TYPE_MISMATCH, "Field is not a method", in, currentInstruction);
                }
                fnRefPos = 1;
            } else for (size_t i = 2; i < in->args.length; i++) {
                if (in->args.args[i].type == FNREF) {
                    if (fnvar == NULL) {
                        runtimeError(FIXME, "fnvar is null (this should not happen)", in, currentInstruction);
                    }
                    if (fnvar->value.type != CUSTOM) {
                        runtimeError(ARG_TYPE_MISMATCH, "Field is not an object", in, currentInstruction);
                    }
                    obj = &fnvar->value;
                    fnvar = findField(*fnvar->value.data.customVal, in->args.args[i].value.refName);
                    if (fnvar == NULL) {
                        runtimeError(UNKNOWN_VARIABLE, "Struct does not contain that field", in, currentInstruction);
                    }
                    if (fnvar->value.type != FUNCTION) {
                        runtimeError(ARG_TYPE_MISMATCH, "Field is not a method", in, currentInstruction);
                    }
                    fnRefPos = i;
                    break;
                } else if (in->args.args[i].type == DIRREF) {
                    if (fnvar == NULL) {
                        runtimeError(FIXME, "fnvar is null (this should not happen)", in, currentInstruction);
                    }
                    if (fnvar->value.type != CUSTOM) {
                        runtimeError(ARG_TYPE_MISMATCH, "Field is not an object", in, currentInstruction);
                    }
                    fnvar = findField(*fnvar->value.data.customVal, in->args.args[i].value.refName);
                    if (fnvar == NULL) {
                        runtimeError(UNKNOWN_VARIABLE, "Struct does not contain that field", in, currentInstruction);
                    }
                } else {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef or FnRef for callmethod args", in, currentInstruction);
                }
            }

            if (fnRefPos == 0) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a FunctionRef after field list", in, currentInstruction);
            }

            GroundFunction* function = fnvar->value.data.fnVal;
            if (function->argSize < in->args.length - fnRefPos - 2) {
                runtimeError(TOO_FEW_ARGS, "Incorrect amount of arguments provided for function", in, currentInstruction);
            }
            if (function->argSize > in->args.length - fnRefPos - 2) {
                runtimeError(TOO_MANY_ARGS, "Incorrect amount of arguments provided for function", in, currentInstruction);
            }
            if (function->isNative) {
                List argsList = createList();
                for (size_t i = 0; i < function->argSize; i++) {
                    if (in->args.args[i + fnRefPos + 1].type != VALUE) {
                        runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value", in, currentInstruction);
                    }
                    if (function->nativeFn) {
                        if (function->args[i].type != ANY && in->args.args[i + fnRefPos + 1].value.value.type != function->args[i].type) {
                            runtimeError(ARG_TYPE_MISMATCH, "Mismatched function argument types", in, currentInstruction);
                        }
                    } else {
                        if (function->args[i].type != ANY && !checkFnTypes(&in->args.args[i + fnRefPos + 1].value.value, &function->args[i])) {
                            runtimeError(ARG_TYPE_MISMATCH, "Mismatched function argument types", in, currentInstruction);
                        }
                    }
                    appendToList(&argsList, in->args.args[i + fnRefPos + 1].value.value);
                }

                GroundScope newscope = {
                    .labels = NULL,
                    .variables = malloc(sizeof(GroundVariable*)),
                    .isMainScope = false
                };

                if (newscope.variables == NULL) {
                    runtimeError(FIXME, "Failed to allocate memory", in, currentInstruction);
                }

                *newscope.variables = NULL;

                GroundObjectField* tmp;
                GroundObjectField* el;

                HASH_ITER(hh, obj->data.customVal->fields, el, tmp) {
                    addVariable(newscope.variables, el->id, el->value);
                }

                if (function->nativeFn) {
                    GroundValue returnValue = function->nativeFn(&newscope, argsList);
                    if (returnValue.type == ERROR) {
                        returnValue.data.errorVal.line = currentInstruction;
                        returnValue.data.errorVal.hasLine = true;
                        returnValue.data.errorVal.where = in;
                        if (scope->isMainScope) {
                            throwError(&returnValue.data.errorVal);
                        }
                        GroundVariable *var, *varTmp;
                        HASH_ITER(hh, *newscope.variables, var, varTmp) {
                            deleteVariable(newscope.variables, var);
                        }
                        free(newscope.variables);
                        return returnValue;
                    }
                    if (function->returnType != ANY && returnValue.type != function->returnType) {
                         runtimeError(RETURN_TYPE_MISMATCH, "Unexpected return value type from native function", in, currentInstruction);
                    }
                    addVariable(scope->variables, in->args.args[in->args.length - 1].value.refName, returnValue);
                    freeGroundValue(&returnValue);

                    // Copy back modified variables
                    HASH_ITER(hh, obj->data.customVal->fields, el, tmp) {
                        GroundVariable* newscopeVar = findVariable(*newscope.variables, el->id);
                        if (newscopeVar != NULL) {
                            freeGroundValue(&el->value);
                            el->value = copyGroundValue(&newscopeVar->value);
                        }
                    }

                    GroundVariable *var, *varTmp;
                    HASH_ITER(hh, *newscope.variables, var, varTmp) {
                        deleteVariable(newscope.variables, var);
                    }
                    free(newscope.variables);
                }
                free(argsList.values);
            } else {
                GroundScope newScope = copyGroundScope(&function->closure);
                for (size_t i = 0; i < function->argSize; i++) {
                    if (in->args.args[i + fnRefPos + 1].type != VALUE) {
                        runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value", in, currentInstruction);
                    }
                    //if (in->args.args[i + 1].value.value.type != function->args[i].type) {
                    if (function->args[i].type != ANY && !checkFnTypes(&in->args.args[i + fnRefPos + 1].value.value, &function->args[i])) {
                        runtimeError(ARG_TYPE_MISMATCH, "Mismatched function argument types", in, currentInstruction);
                    }
                    addVariable(newScope.variables, function->args[i].name, in->args.args[i + fnRefPos + 1].value.value);
                }
                // Add the object to the scope
                addVariable(newScope.variables, "self", *obj);
                size_t currentCurrentInstruction = currentInstruction;
                currentInstruction = function->startLine;
                GroundValue returnValue = interpretGroundProgram(&function->program, &newScope);
                if (returnValue.type == ERROR) {
                    GroundVariable *var, *varTmp;
                    HASH_ITER(hh, *newScope.variables, var, varTmp) {
                        deleteVariable(newScope.variables, var);
                    }
                    free(newScope.variables);
                    free(newScope.labels);
                    free(newScope.catches);
                    return returnValue;
                }
                if (function->returnType != ANY && returnValue.type != function->returnType) {
                    runtimeError(RETURN_TYPE_MISMATCH, "Unexpected return value type from function", in, currentInstruction);
                }
                addVariable(scope->variables, in->args.args[in->args.length - 1].value.refName, returnValue);
                freeGroundValue(&returnValue);
                currentInstruction = currentCurrentInstruction;

                // Copy out the object
                GroundVariable* objvar = findVariable(*newScope.variables, "self");
                if (objvar == NULL) {
                    runtimeError(UNKNOWN_VARIABLE, "self not found in scope, did you drop the object?", in, currentInstruction);
                }
                freeGroundValue(obj);
                *obj = copyGroundValue(&objvar->value);

                // Clean up newScope variables and pointers
                GroundVariable *var, *varTmp;
                HASH_ITER(hh, *newScope.variables, var, varTmp) {
                    deleteVariable(newScope.variables, var);
                }
                free(newScope.variables);
                free(newScope.labels);
                free(newScope.catches);
            }

            break;

        }

        case USE: {
            if (in->args.length < 1) {
                runtimeError(TOO_FEW_ARGS, "Expecting 1 arg", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE || in->args.args[0].value.value.type != STRING) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a String for arg 1", in, currentInstruction);
            }

            char* libName = in->args.args[0].value.value.data.stringVal;
            char path[1024];
            int found = 0;

            char* envPath = getenv("GROUND_LIBS");

            if (envPath) {
                snprintf(path, sizeof(path), "%s/%s.grnd", envPath, libName);
                if (access(path, F_OK) == 0) found = 1;
            }

            if (!found) {
                snprintf(path, sizeof(path), "/usr/lib/ground/%s.grnd", libName);
                if (access(path, F_OK) == 0) found = 1;
            }

            if (!found) {
                snprintf(path, sizeof(path), "%s.grnd", libName);
                 if (access(path, F_OK) == 0) found = 1;
            }

            if (!found) {
                char errorMsg[1100];
                snprintf(errorMsg, sizeof(errorMsg), "Could not find library: %s", libName);
                runtimeError(FIXME, errorMsg, in, currentInstruction);
            }

            char* fileContents = getFileContents(path);

            GroundProgram program = parseFile(fileContents);
            free(fileContents);

            GroundScope newScope = {
                    .variables = scope->variables,
            .labels = malloc(sizeof(GroundLabel*)),
            .isMainScope = false
            };

            *newScope.labels = NULL;

            int ci = currentInstruction;

            interpretGroundProgram(&program, &newScope);

            currentInstruction = ci;

            break;
        }

        case EXTERN: {
	    #ifdef _WIN32
	    runtimeError(FIXME, "No Windows support for extern, sucker", in, currentInstruction);
	    #endif
	    #ifndef _WIN32
            if (in->args.length < 1) {
                runtimeError(TOO_FEW_ARGS, "Expecting 1 arg", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE || in->args.args[0].value.value.type != STRING) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a String for arg 1", in, currentInstruction);
            }

            char* libName = in->args.args[0].value.value.data.stringVal;
            char path[1024];
            int found = 0;

            // care about mac and windows later
            char* extension = "so";

            char* envPath = getenv("GROUND_LIBS");

            if (envPath) {
                snprintf(path, sizeof(path), "%s/%s.%s", envPath, libName, extension);
                if (access(path, F_OK) == 0) found = 1;
            }

            if (!found) {
                snprintf(path, sizeof(path), "/usr/lib/ground/%s.%s", libName, extension);
                if (access(path, F_OK) == 0) found = 1;
            }
             if (!found) {
                snprintf(path, sizeof(path), "./%s.%s", libName, extension);
                 if (access(path, F_OK) == 0) found = 1;
            }

            if (!found) {
                char errorMsg[1100];
                snprintf(errorMsg, sizeof(errorMsg), "Could not find external library: %s, in path: %s", libName, path);
                runtimeError(FIXME, errorMsg, in, currentInstruction);
            }

            void* handle = dlopen(path, RTLD_LAZY);
            if (!handle) {
                runtimeError(FIXME, dlerror(), in, currentInstruction);
            }

            typedef void (*GroundInitFn)(GroundScope*);
            GroundInitFn initFn = (GroundInitFn)dlsym(handle, "ground_init");

            if (!initFn) {
                 runtimeError(FIXME, "Could not find 'ground_init' symbol in library", in, currentInstruction);
            }

            initFn(scope);
	    #endif
            break;
        }

        case INIT: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != TYPEREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a TypeRef for arg 2", in, currentInstruction);
            }

            GroundValue gv;

            switch (stringToValueType(in->args.args[1].value.refName)) {
                case INT: {
                    gv = createIntGroundValue(0);
                    break;
                }
                case DOUBLE: {
                    gv = createDoubleGroundValue(0);
                    break;
                }
                case STRING: {
                    gv = createStringGroundValue("");
                    break;
                }
                case CHAR: {
                    gv = createCharGroundValue('\0');
                    break;
                }
                case BOOL: {
                    gv = createBoolGroundValue(false);
                    break;
                }
                case LIST: {
                    gv = createListGroundValue(createList());
                    break;
                }
                case FUNCTION: {
                    GroundFunction* gf = createGroundFunction();
                    gf->returnType = NONE;
                    gv = createFunctionGroundValue(gf);
                    break;
                }
                case STRUCTVAL: {
                    gv.type = STRUCTVAL;
                    gv.data.structVal = malloc(sizeof(GroundStruct));
                    *gv.data.structVal = createStruct();
                    break;
                }
                case CUSTOM: {
                    GroundVariable* var = findVariable(*scope->variables, in->args.args[1].value.refName);
                    if (var == NULL) {
                        runtimeError(UNKNOWN_VARIABLE, "Couldn't find the specified type", in, currentInstruction);
                    }
                    if (var->value.type != STRUCTVAL) {
                        runtimeError(ARG_TYPE_MISMATCH, "TypeRef does not reference a struct", in, currentInstruction);
                    }
                    GroundStruct* gstruct = var->value.data.structVal;
                    gv.type = CUSTOM;
                    gv.data.customVal = malloc(sizeof(GroundObject));
                    *gv.data.customVal = createObject(*gstruct);
                    gv.customType = gstruct;
                    break;
                }
                case NONE: {
                    gv.type = NONE;
                    break;
                }
                default: {
                    runtimeError(FIXME, "Reached should-be-impossible state", in, currentInstruction);
                    break;
                }
            }
            addVariable(scope->variables, in->args.args[0].value.refName, gv);
            if (gv.type == CUSTOM) {
                gv.customType = NULL;
            }
            freeGroundValue(&gv);
            break;
        }

        /*
         * OBJECTS
         * Allows manipulation of Ground objects.
         */
        // getfield $obj &field &result
        case GETFIELD: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.length > 3) {
                runtimeError(TOO_MANY_ARGS, "Expecting 3 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Object for arg 1", in, currentInstruction);
            }
            if (in->args.args[0].value.value.type != CUSTOM) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting an Object for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 2", in, currentInstruction);
            }
            if (in->args.args[2].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 3", in, currentInstruction);
            }

            GroundObjectField* field = findField(*in->args.args[0].value.value.data.customVal, in->args.args[1].value.refName);
            if (field == NULL) {
                runtimeError(UNKNOWN_VARIABLE, "Struct does not contain that field", in, currentInstruction);
            }
            addVariable(scope->variables, in->args.args[2].value.refName, field->value);

            break;
        }
        // setfield &obj &field $value
        // also allows setting nested fields with:
        //      setfield &obj &field1 &field2 &field3 ... $value
        case SETFIELD: {
            if (in->args.length < 3) {
                runtimeError(TOO_FEW_ARGS, "Expecting 3 or more args", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to an Object for arg 1", in, currentInstruction);
            }
            // Check everything is a DIRREF wihle looping through the fields
            if (in->args.args[in->args.length - 1].type != VALUE) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a Value for last arg", in, currentInstruction);
            }

            GroundVariable* var = findVariable(*scope->variables, in->args.args[0].value.refName);
            if (var == NULL) {
                runtimeError(UNKNOWN_VARIABLE, "Could not find that object", in, currentInstruction);
            }
            if (var->value.type != CUSTOM) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef to an Object for arg 1", in, currentInstruction);
            }

            GroundObjectField* field = findField(*var->value.data.customVal, in->args.args[1].value.refName);
            if (field == NULL) {
                runtimeError(UNKNOWN_VARIABLE, "Struct does not contain that field", in, currentInstruction);
            }

            for (size_t i = 2; i < in->args.length - 1; i++) {
                if (field == NULL) {
                    runtimeError(FIXME, "Field is null, this should have errored beforehand", in, currentInstruction);
                }
                if (in->args.args[i].type != DIRREF) {
                    runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for field setter args", in, currentInstruction);
                }
                if (field->value.type != CUSTOM) {
                    runtimeError(ARG_TYPE_MISMATCH, "Field is not an object", in, currentInstruction);
                }
                field = findField(*field->value.data.customVal, in->args.args[i].value.refName);
                if (field == NULL) {
                    runtimeError(UNKNOWN_VARIABLE, "Struct does not contain that field", in, currentInstruction);
                }
            }

            if (field->value.type != in->args.args[in->args.length - 1].value.value.type) {
                runtimeError(ARG_TYPE_MISMATCH, "Field type and provided type do not match", in, currentInstruction);
            }

            field->value = copyGroundValue(&in->args.args[in->args.length - 1].value.value);
            break;
        }

        case DROP: {
            if (in->args.length < 1) {
                runtimeError(TOO_FEW_ARGS, "Expecting 1 arg", in, currentInstruction);
            }
            if (in->args.length > 1) {
                runtimeError(TOO_MANY_ARGS, "Expecting 1 arg", in, currentInstruction);
            }
            if (in->args.args[0].type != DIRREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a DirectRef for arg 1", in, currentInstruction);
            }
            GroundVariable* var = findVariable(*scope->variables, in->args.args[0].value.refName);
            if (!var) {
                runtimeError(UNKNOWN_VARIABLE, NULL, in, currentInstruction);
            }
            deleteVariable(scope->variables, var);
            break;
        }


        case THROW: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE || in->args.args[0].value.value.type != STRING) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a String value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != VALUE || in->args.args[1].value.value.type != STRING) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a String value for arg 2", in, currentInstruction);
            }

            return createErrorGroundValue(
                createGroundError(
                    in->args.args[1].value.value.data.stringVal,
                    in->args.args[0].value.value.data.stringVal,
                    in,
                    (size_t*)&currentInstruction
                )
            );
        }
        case CATCH: {
            if (in->args.length < 2) {
                runtimeError(TOO_FEW_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.length > 2) {
                runtimeError(TOO_MANY_ARGS, "Expecting 2 args", in, currentInstruction);
            }
            if (in->args.args[0].type != VALUE || in->args.args[0].value.value.type != STRING) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a String value for arg 1", in, currentInstruction);
            }
            if (in->args.args[1].type != LINEREF) {
                runtimeError(ARG_TYPE_MISMATCH, "Expecting a LineRef for arg 2", in, currentInstruction);
            }

            GroundLabel* label = findLabel(*scope->labels, in->args.args[1].value.refName);
            if (label == NULL) {
                runtimeError(UNKNOWN_LABEL, NULL, in, currentInstruction);
            }

            GroundCatch catch = {
                .label = label,
            };
            snprintf(catch.id, sizeof(catch.id), "%s", in->args.args[0].value.value.data.stringVal);

            HASH_ADD_STR(*scope->catches, id, &catch);
            break;
        }

        /*
         * License for REPL
         */

        case LICENSE: {
            printf("                    GNU GENERAL PUBLIC LICENSE\n                       Version 3, 29 June 2007\n\n Copyright (C) 2007 Free Software Foundation, Inc. <https://fsf.org/>\n Everyone is permitted to copy and distribute verbatim copies\n of this license document, but changing it is not allowed.\n\n                            Preamble\n\n  The GNU General Public License is a free, copyleft license for\nsoftware and other kinds of works.\n\n  The licenses for most software and other practical works are designed\nto take away your freedom to share and change the works.  By contrast,\nthe GNU General Public License is intended to guarantee your freedom to\nshare and change all versions of a program--to make sure it remains free\nsoftware for all its users.  We, the Free Software Foundation, use the\nGNU General Public License for most of our software; it applies also to\nany other work released this way by its authors.  You can apply it to\nyour programs, too.\n\n  When we speak of free software, we are referring to freedom, not\nprice.  Our General Public Licenses are designed to make sure that you\nhave the freedom to distribute copies of free software (and charge for\nthem if you wish), that you receive source code or can get it if you\nwant it, that you can change the software or use pieces of it in new\nfree programs, and that you know you can do these things.\n\n  To protect your rights, we need to prevent others from denying you\nthese rights or asking you to surrender the rights.  Therefore, you have\ncertain responsibilities if you distribute copies of the software, or if\nyou modify it: responsibilities to respect the freedom of others.\n\n  For example, if you distribute copies of such a program, whether\ngratis or for a fee, you must pass on to the recipients the same\nfreedoms that you received.  You must make sure that they, too, receive\nor can get the source code.  And you must show them these terms so they\nknow their rights.\n\n  Developers that use the GNU GPL protect your rights with two steps:\n(1) assert copyright on the software, and (2) offer you this License\ngiving you legal permission to copy, distribute and/or modify it.\n\n  For the developers' and authors' protection, the GPL clearly explains\nthat there is no warranty for this free software.  For both users' and\nauthors' sake, the GPL requires that modified versions be marked as\nchanged, so that their problems will not be attributed erroneously to\nauthors of previous versions.\n\n  Some devices are designed to deny users access to install or run\nmodified versions of the software inside them, although the manufacturer\ncan do so.  This is fundamentally incompatible with the aim of\nprotecting users' freedom to change the software.  The systematic\npattern of such abuse occurs in the area of products for individuals to\nuse, which is precisely where it is most unacceptable.  Therefore, we\nhave designed this version of the GPL to prohibit the practice for those\nproducts.  If such problems arise substantially in other domains, we\nstand ready to extend this provision to those domains in future versions\nof the GPL, as needed to protect the freedom of users.\n\n  Finally, every program is threatened constantly by software patents.\nStates should not allow patents to restrict development and use of\nsoftware on general-purpose computers, but in those that do, we wish to\navoid the special danger that patents applied to a free program could\nmake it effectively proprietary.  To prevent this, the GPL assures that\npatents cannot be used to render the program non-free.\n\n  The precise terms and conditions for copying, distribution and\nmodification follow.\n\n                       TERMS AND CONDITIONS\n\n  0. Definitions.\n\n  \"This License\" refers to version 3 of the GNU General Public License.\n\n  \"Copyright\" also means copyright-like laws that apply to other kinds of\nworks, such as semiconductor masks.\n\n  \"The Program\" refers to any copyrightable work licensed under this\nLicense.  Each licensee is addressed as \"you\".  \"Licensees\" and\n\"recipients\" may be individuals or organizations.\n\n  To \"modify\" a work means to copy from or adapt all or part of the work\nin a fashion requiring copyright permission, other than the making of an\nexact copy.  The resulting work is called a \"modified version\" of the\nearlier work or a work \"based on\" the earlier work.\n\n  A \"covered work\" means either the unmodified Program or a work based\non the Program.\n\n  To \"propagate\" a work means to do anything with it that, without\npermission, would make you directly or secondarily liable for\ninfringement under applicable copyright law, except executing it on a\ncomputer or modifying a private copy.  Propagation includes copying,\ndistribution (with or without modification), making available to the\npublic, and in some countries other activities as well.\n\n  To \"convey\" a work means any kind of propagation that enables other\nparties to make or receive copies.  Mere interaction with a user through\na computer network, with no transfer of a copy, is not conveying.\n\n  An interactive user interface displays \"Appropriate Legal Notices\"\nto the extent that it includes a convenient and prominently visible\nfeature that (1) displays an appropriate copyright notice, and (2)\ntells the user that there is no warranty for the work (except to the\nextent that warranties are provided), that licensees may convey the\nwork under this License, and how to view a copy of this License.  If\nthe interface presents a list of user commands or options, such as a\nmenu, a prominent item in the list meets this criterion.\n\n  1. Source Code.\n\n  The \"source code\" for a work means the preferred form of the work\nfor making modifications to it.  \"Object code\" means any non-source\nform of a work.\n\n  A \"Standard Interface\" means an interface that either is an official\nstandard defined by a recognized standards body, or, in the case of\ninterfaces specified for a particular programming language, one that\nis widely used among developers working in that language.\n\n  The \"System Libraries\" of an executable work include anything, other\nthan the work as a whole, that (a) is included in the normal form of\npackaging a Major Component, but which is not part of that Major\nComponent, and (b) serves only to enable use of the work with that\nMajor Component, or to implement a Standard Interface for which an\nimplementation is available to the public in source code form.  A\n\"Major Component\", in this context, means a major essential component\n(kernel, window system, and so on) of the specific operating system\n(if any) on which the executable work runs, or a compiler used to\nproduce the work, or an object code interpreter used to run it.\n\n  The \"Corresponding Source\" for a work in object code form means all\nthe source code needed to generate, install, and (for an executable\nwork) run the object code and to modify the work, including scripts to\ncontrol those activities.  However, it does not include the work's\nSystem Libraries, or general-purpose tools or generally available free\nprograms which are used unmodified in performing those activities but\nwhich are not part of the work.  For example, Corresponding Source\nincludes interface definition files associated with source files for\nthe work, and the source code for shared libraries and dynamically\nlinked subprograms that the work is specifically designed to require,\nsuch as by intimate data communication or control flow between those\nsubprograms and other parts of the work.\n\n  The Corresponding Source need not include anything that users\ncan regenerate automatically from other parts of the Corresponding\nSource.\n\n  The Corresponding Source for a work in source code form is that\nsame work.\n\n  2. Basic Permissions.\n\n  All rights granted under this License are granted for the term of\ncopyright on the Program, and are irrevocable provided the stated\nconditions are met.  This License explicitly affirms your unlimited\npermission to run the unmodified Program.  The output from running a\ncovered work is covered by this License only if the output, given its\ncontent, constitutes a covered work.  This License acknowledges your\nrights of fair use or other equivalent, as provided by copyright law.\n\n  You may make, run and propagate covered works that you do not\nconvey, without conditions so long as your license otherwise remains\nin force.  You may convey covered works to others for the sole purpose\nof having them make modifications exclusively for you, or provide you\nwith facilities for running those works, provided that you comply with\nthe terms of this License in conveying all material for which you do\nnot control copyright.  Those thus making or running the covered works\nfor you must do so exclusively on your behalf, under your direction\nand control, on terms that prohibit them from making any copies of\nyour copyrighted material outside their relationship with you.\n\n  Conveying under any other circumstances is permitted solely under\nthe conditions stated below.  Sublicensing is not allowed; section 10\nmakes it unnecessary.\n\n  3. Protecting Users' Legal Rights From Anti-Circumvention Law.\n\n  No covered work shall be deemed part of an effective technological\nmeasure under any applicable law fulfilling obligations under article\n11 of the WIPO copyright treaty adopted on 20 December 1996, or\nsimilar laws prohibiting or restricting circumvention of such\nmeasures.\n\n  When you convey a covered work, you waive any legal power to forbid\ncircumvention of technological measures to the extent such circumvention\nis effected by exercising rights under this License with respect to\nthe covered work, and you disclaim any intention to limit operation or\nmodification of the work as a means of enforcing, against the work's\nusers, your or third parties' legal rights to forbid circumvention of\ntechnological measures.\n\n  4. Conveying Verbatim Copies.\n\n  You may convey verbatim copies of the Program's source code as you\nreceive it, in any medium, provided that you conspicuously and\nappropriately publish on each copy an appropriate copyright notice;\nkeep intact all notices stating that this License and any\nnon-permissive terms added in accord with section 7 apply to the code;\nkeep intact all notices of the absence of any warranty; and give all\nrecipients a copy of this License along with the Program.\n\n  You may charge any price or no price for each copy that you convey,\nand you may offer support or warranty protection for a fee.\n\n  5. Conveying Modified Source Versions.\n\n  You may convey a work based on the Program, or the modifications to\nproduce it from the Program, in the form of source code under the\nterms of section 4, provided that you also meet all of these conditions:\n\n    a) The work must carry prominent notices stating that you modified\n    it, and giving a relevant date.\n\n    b) The work must carry prominent notices stating that it is\n    released under this License and any conditions added under section\n    7.  This requirement modifies the requirement in section 4 to\n    \"keep intact all notices\".\n\n    c) You must license the entire work, as a whole, under this\n    License to anyone who comes into possession of a copy.  This\n    License will therefore apply, along with any applicable section 7\n    additional terms, to the whole of the work, and all its parts,\n    regardless of how they are packaged.  This License gives no\n    permission to license the work in any other way, but it does not\n    invalidate such permission if you have separately received it.\n\n    d) If the work has interactive user interfaces, each must display\n    Appropriate Legal Notices; however, if the Program has interactive\n    interfaces that do not display Appropriate Legal Notices, your\n    work need not make them do so.\n\n  A compilation of a covered work with other separate and independent\nworks, which are not by their nature extensions of the covered work,\nand which are not combined with it such as to form a larger program,\nin or on a volume of a storage or distribution medium, is called an\n\"aggregate\" if the compilation and its resulting copyright are not\nused to limit the access or legal rights of the compilation's users\nbeyond what the individual works permit.  Inclusion of a covered work\nin an aggregate does not cause this License to apply to the other\nparts of the aggregate.\n\n  6. Conveying Non-Source Forms.\n\n  You may convey a covered work in object code form under the terms\nof sections 4 and 5, provided that you also convey the\nmachine-readable Corresponding Source under the terms of this License,\nin one of these ways:\n\n    a) Convey the object code in, or embodied in, a physical product\n    (including a physical distribution medium), accompanied by the\n    Corresponding Source fixed on a durable physical medium\n    customarily used for software interchange.\n\n    b) Convey the object code in, or embodied in, a physical product\n    (including a physical distribution medium), accompanied by a\n    written offer, valid for at least three years and valid for as\n    long as you offer spare parts or customer support for that product\n    model, to give anyone who possesses the object code either (1) a\n    copy of the Corresponding Source for all the software in the\n    product that is covered by this License, on a durable physical\n    medium customarily used for software interchange, for a price no\n    more than your reasonable cost of physically performing this\n    conveying of source, or (2) access to copy the\n    Corresponding Source from a network server at no charge.\n\n    c) Convey individual copies of the object code with a copy of the\n    written offer to provide the Corresponding Source.  This\n    alternative is allowed only occasionally and noncommercially, and\n    only if you received the object code with such an offer, in accord\n    with subsection 6b.\n\n    d) Convey the object code by offering access from a designated\n    place (gratis or for a charge), and offer equivalent access to the\n    Corresponding Source in the same way through the same place at no\n    further charge.  You need not require recipients to copy the\n    Corresponding Source along with the object code.  If the place to\n    copy the object code is a network server, the Corresponding Source\n    may be on a different server (operated by you or a third party)\n    that supports equivalent copying facilities, provided you maintain\n    clear directions next to the object code saying where to find the\n    Corresponding Source.  Regardless of what server hosts the\n    Corresponding Source, you remain obligated to ensure that it is\n    available for as long as needed to satisfy these requirements.\n\n    e) Convey the object code using peer-to-peer transmission, provided\n    you inform other peers where the object code and Corresponding\n    Source of the work are being offered to the general public at no\n    charge under subsection 6d.\n\n  A separable portion of the object code, whose source code is excluded\nfrom the Corresponding Source as a System Library, need not be\nincluded in conveying the object code work.\n\n  A \"User Product\" is either (1) a \"consumer product\", which means any\ntangible personal property which is normally used for personal, family,\nor household purposes, or (2) anything designed or sold for incorporation\ninto a dwelling.  In determining whether a product is a consumer product,\ndoubtful cases shall be resolved in favor of coverage.  For a particular\nproduct received by a particular user, \"normally used\" refers to a\ntypical or common use of that class of product, regardless of the status\nof the particular user or of the way in which the particular user\nactually uses, or expects or is expected to use, the product.  A product\nis a consumer product regardless of whether the product has substantial\ncommercial, industrial or non-consumer uses, unless such uses represent\nthe only significant mode of use of the product.\n\n  \"Installation Information\" for a User Product means any methods,\nprocedures, authorization keys, or other information required to install\nand execute modified versions of a covered work in that User Product from\na modified version of its Corresponding Source.  The information must\nsuffice to ensure that the continued functioning of the modified object\ncode is in no case prevented or interfered with solely because\nmodification has been made.\n\n  If you convey an object code work under this section in, or with, or\nspecifically for use in, a User Product, and the conveying occurs as\npart of a transaction in which the right of possession and use of the\nUser Product is transferred to the recipient in perpetuity or for a\nfixed term (regardless of how the transaction is characterized), the\nCorresponding Source conveyed under this section must be accompanied\nby the Installation Information.  But this requirement does not apply\nif neither you nor any third party retains the ability to install\nmodified object code on the User Product (for example, the work has\nbeen installed in ROM).\n\n  The requirement to provide Installation Information does not include a\nrequirement to continue to provide support service, warranty, or updates\nfor a work that has been modified or installed by the recipient, or for\nthe User Product in which it has been modified or installed.  Access to a\nnetwork may be denied when the modification itself materially and\nadversely affects the operation of the network or violates the rules and\nprotocols for communication across the network.\n\n  Corresponding Source conveyed, and Installation Information provided,\nin accord with this section must be in a format that is publicly\ndocumented (and with an implementation available to the public in\nsource code form), and must require no special password or key for\nunpacking, reading or copying.\n\n  7. Additional Terms.\n\n  \"Additional permissions\" are terms that supplement the terms of this\nLicense by making exceptions from one or more of its conditions.\nAdditional permissions that are applicable to the entire Program shall\nbe treated as though they were included in this License, to the extent\nthat they are valid under applicable law.  If additional permissions\napply only to part of the Program, that part may be used separately\nunder those permissions, but the entire Program remains governed by\nthis License without regard to the additional permissions.\n\n  When you convey a copy of a covered work, you may at your option\nremove any additional permissions from that copy, or from any part of\nit.  (Additional permissions may be written to require their own\nremoval in certain cases when you modify the work.)  You may place\nadditional permissions on material, added by you to a covered work,\nfor which you have or can give appropriate copyright permission.\n\n  Notwithstanding any other provision of this License, for material you\nadd to a covered work, you may (if authorized by the copyright holders of\nthat material) supplement the terms of this License with terms:\n\n    a) Disclaiming warranty or limiting liability differently from the\n    terms of sections 15 and 16 of this License; or\n\n    b) Requiring preservation of specified reasonable legal notices or\n    author attributions in that material or in the Appropriate Legal\n    Notices displayed by works containing it; or\n\n    c) Prohibiting misrepresentation of the origin of that material, or\n    requiring that modified versions of such material be marked in\n    reasonable ways as different from the original version; or\n\n    d) Limiting the use for publicity purposes of names of licensors or\n    authors of the material; or\n\n    e) Declining to grant rights under trademark law for use of some\n    trade names, trademarks, or service marks; or\n\n    f) Requiring indemnification of licensors and authors of that\n    material by anyone who conveys the material (or modified versions of\n    it) with contractual assumptions of liability to the recipient, for\n    any liability that these contractual assumptions directly impose on\n    those licensors and authors.\n\n  All other non-permissive additional terms are considered \"further\nrestrictions\" within the meaning of section 10.  If the Program as you\nreceived it, or any part of it, contains a notice stating that it is\ngoverned by this License along with a term that is a further\nrestriction, you may remove that term.  If a license document contains\na further restriction but permits relicensing or conveying under this\nLicense, you may add to a covered work material governed by the terms\nof that license document, provided that the further restriction does\nnot survive such relicensing or conveying.\n\n  If you add terms to a covered work in accord with this section, you\nmust place, in the relevant source files, a statement of the\nadditional terms that apply to those files, or a notice indicating\nwhere to find the applicable terms.\n\n  Additional terms, permissive or non-permissive, may be stated in the\nform of a separately written license, or stated as exceptions;\nthe above requirements apply either way.\n\n  8. Termination.\n\n  You may not propagate or modify a covered work except as expressly\nprovided under this License.  Any attempt otherwise to propagate or\nmodify it is void, and will automatically terminate your rights under\nthis License (including any patent licenses granted under the third\nparagraph of section 11).\n\n  However, if you cease all violation of this License, then your\nlicense from a particular copyright holder is reinstated (a)\nprovisionally, unless and until the copyright holder explicitly and\nfinally terminates your license, and (b) permanently, if the copyright\nholder fails to notify you of the violation by some reasonable means\nprior to 60 days after the cessation.\n\n  Moreover, your license from a particular copyright holder is\nreinstated permanently if the copyright holder notifies you of the\nviolation by some reasonable means, this is the first time you have\nreceived notice of violation of this License (for any work) from that\ncopyright holder, and you cure the violation prior to 30 days after\nyour receipt of the notice.\n\n  Termination of your rights under this section does not terminate the\nlicenses of parties who have received copies or rights from you under\nthis License.  If your rights have been terminated and not permanently\nreinstated, you do not qualify to receive new licenses for the same\nmaterial under section 10.\n\n  9. Acceptance Not Required for Having Copies.\n\n  You are not required to accept this License in order to receive or\nrun a copy of the Program.  Ancillary propagation of a covered work\noccurring solely as a consequence of using peer-to-peer transmission\nto receive a copy likewise does not require acceptance.  However,\nnothing other than this License grants you permission to propagate or\nmodify any covered work.  These actions infringe copyright if you do\nnot accept this License.  Therefore, by modifying or propagating a\ncovered work, you indicate your acceptance of this License to do so.\n\n  10. Automatic Licensing of Downstream Recipients.\n\n  Each time you convey a covered work, the recipient automatically\nreceives a license from the original licensors, to run, modify and\npropagate that work, subject to this License.  You are not responsible\nfor enforcing compliance by third parties with this License.\n\n  An \"entity transaction\" is a transaction transferring control of an\norganization, or substantially all assets of one, or subdividing an\norganization, or merging organizations.  If propagation of a covered\nwork results from an entity transaction, each party to that\ntransaction who receives a copy of the work also receives whatever\nlicenses to the work the party's predecessor in interest had or could\ngive under the previous paragraph, plus a right to possession of the\nCorresponding Source of the work from the predecessor in interest, if\nthe predecessor has it or can get it with reasonable efforts.\n\n  You may not impose any further restrictions on the exercise of the\nrights granted or affirmed under this License.  For example, you may\nnot impose a license fee, royalty, or other charge for exercise of\nrights granted under this License, and you may not initiate litigation\n(including a cross-claim or counterclaim in a lawsuit) alleging that\nany patent claim is infringed by making, using, selling, offering for\nsale, or importing the Program or any portion of it.\n\n  11. Patents.\n\n  A \"contributor\" is a copyright holder who authorizes use under this\nLicense of the Program or a work on which the Program is based.  The\nwork thus licensed is called the contributor's \"contributor version\".\n\n  A contributor's \"essential patent claims\" are all patent claims\nowned or controlled by the contributor, whether already acquired or\nhereafter acquired, that would be infringed by some manner, permitted\nby this License, of making, using, or selling its contributor version,\nbut do not include claims that would be infringed only as a\nconsequence of further modification of the contributor version.  For\npurposes of this definition, \"control\" includes the right to grant\npatent sublicenses in a manner consistent with the requirements of\nthis License.\n\n  Each contributor grants you a non-exclusive, worldwide, royalty-free\npatent license under the contributor's essential patent claims, to\nmake, use, sell, offer for sale, import and otherwise run, modify and\npropagate the contents of its contributor version.\n\n  In the following three paragraphs, a \"patent license\" is any express\nagreement or commitment, however denominated, not to enforce a patent\n(such as an express permission to practice a patent or covenant not to\nsue for patent infringement).  To \"grant\" such a patent license to a\nparty means to make such an agreement or commitment not to enforce a\npatent against the party.\n\n  If you convey a covered work, knowingly relying on a patent license,\nand the Corresponding Source of the work is not available for anyone\nto copy, free of charge and under the terms of this License, through a\npublicly available network server or other readily accessible means,\nthen you must either (1) cause the Corresponding Source to be so\navailable, or (2) arrange to deprive yourself of the benefit of the\npatent license for this particular work, or (3) arrange, in a manner\nconsistent with the requirements of this License, to extend the patent\nlicense to downstream recipients.  \"Knowingly relying\" means you have\nactual knowledge that, but for the patent license, your conveying the\ncovered work in a country, or your recipient's use of the covered work\nin a country, would infringe one or more identifiable patents in that\ncountry that you have reason to believe are valid.\n\n  If, pursuant to or in connection with a single transaction or\narrangement, you convey, or propagate by procuring conveyance of, a\ncovered work, and grant a patent license to some of the parties\nreceiving the covered work authorizing them to use, propagate, modify\nor convey a specific copy of the covered work, then the patent license\nyou grant is automatically extended to all recipients of the covered\nwork and works based on it.\n\n  A patent license is \"discriminatory\" if it does not include within\nthe scope of its coverage, prohibits the exercise of, or is\nconditioned on the non-exercise of one or more of the rights that are\nspecifically granted under this License.  You may not convey a covered\nwork if you are a party to an arrangement with a third party that is\nin the business of distributing software, under which you make payment\nto the third party based on the extent of your activity of conveying\nthe work, and under which the third party grants, to any of the\nparties who would receive the covered work from you, a discriminatory\npatent license (a) in connection with copies of the covered work\nconveyed by you (or copies made from those copies), or (b) primarily\nfor and in connection with specific products or compilations that\ncontain the covered work, unless you entered into that arrangement,\nor that patent license was granted, prior to 28 March 2007.\n\n  Nothing in this License shall be construed as excluding or limiting\nany implied license or other defenses to infringement that may\notherwise be available to you under applicable patent law.\n\n  12. No Surrender of Others' Freedom.\n\n  If conditions are imposed on you (whether by court order, agreement or\notherwise) that contradict the conditions of this License, they do not\nexcuse you from the conditions of this License.  If you cannot convey a\ncovered work so as to satisfy simultaneously your obligations under this\nLicense and any other pertinent obligations, then as a consequence you may\nnot convey it at all.  For example, if you agree to terms that obligate you\nto collect a royalty for further conveying from those to whom you convey\nthe Program, the only way you could satisfy both those terms and this\nLicense would be to refrain entirely from conveying the Program.\n\n  13. Use with the GNU Affero General Public License.\n\n  Notwithstanding any other provision of this License, you have\npermission to link or combine any covered work with a work licensed\nunder version 3 of the GNU Affero General Public License into a single\ncombined work, and to convey the resulting work.  The terms of this\nLicense will continue to apply to the part which is the covered work,\nbut the special requirements of the GNU Affero General Public License,\nsection 13, concerning interaction through a network will apply to the\ncombination as such.\n\n  14. Revised Versions of this License.\n\n  The Free Software Foundation may publish revised and/or new versions of\nthe GNU General Public License from time to time.  Such new versions will\nbe similar in spirit to the present version, but may differ in detail to\naddress new problems or concerns.\n\n  Each version is given a distinguishing version number.  If the\nProgram specifies that a certain numbered version of the GNU General\nPublic License \"or any later version\" applies to it, you have the\noption of following the terms and conditions either of that numbered\nversion or of any later version published by the Free Software\nFoundation.  If the Program does not specify a version number of the\nGNU General Public License, you may choose any version ever published\nby the Free Software Foundation.\n\n  If the Program specifies that a proxy can decide which future\nversions of the GNU General Public License can be used, that proxy's\npublic statement of acceptance of a version permanently authorizes you\nto choose that version for the Program.\n\n  Later license versions may give you additional or different\npermissions.  However, no additional obligations are imposed on any\nauthor or copyright holder as a result of your choosing to follow a\nlater version.\n\n  15. Disclaimer of Warranty.\n\n  THERE IS NO WARRANTY FOR THE PROGRAM, TO THE EXTENT PERMITTED BY\nAPPLICABLE LAW.  EXCEPT WHEN OTHERWISE STATED IN WRITING THE COPYRIGHT\nHOLDERS AND/OR OTHER PARTIES PROVIDE THE PROGRAM \"AS IS\" WITHOUT WARRANTY\nOF ANY KIND, EITHER EXPRESSED OR IMPLIED, INCLUDING, BUT NOT LIMITED TO,\nTHE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR\nPURPOSE.  THE ENTIRE RISK AS TO THE QUALITY AND PERFORMANCE OF THE PROGRAM\nIS WITH YOU.  SHOULD THE PROGRAM PROVE DEFECTIVE, YOU ASSUME THE COST OF\nALL NECESSARY SERVICING, REPAIR OR CORRECTION.\n\n  16. Limitation of Liability.\n\n  IN NO EVENT UNLESS REQUIRED BY APPLICABLE LAW OR AGREED TO IN WRITING\nWILL ANY COPYRIGHT HOLDER, OR ANY OTHER PARTY WHO MODIFIES AND/OR CONVEYS\nTHE PROGRAM AS PERMITTED ABOVE, BE LIABLE TO YOU FOR DAMAGES, INCLUDING ANY\nGENERAL, SPECIAL, INCIDENTAL OR CONSEQUENTIAL DAMAGES ARISING OUT OF THE\nUSE OR INABILITY TO USE THE PROGRAM (INCLUDING BUT NOT LIMITED TO LOSS OF\nDATA OR DATA BEING RENDERED INACCURATE OR LOSSES SUSTAINED BY YOU OR THIRD\nPARTIES OR A FAILURE OF THE PROGRAM TO OPERATE WITH ANY OTHER PROGRAMS),\nEVEN IF SUCH HOLDER OR OTHER PARTY HAS BEEN ADVISED OF THE POSSIBILITY OF\nSUCH DAMAGES.\n\n  17. Interpretation of Sections 15 and 16.\n\n  If the disclaimer of warranty and limitation of liability provided\nabove cannot be given local legal effect according to their terms,\nreviewing courts shall apply local law that most closely approximates\nan absolute waiver of all civil liability in connection with the\nProgram, unless a warranty or assumption of liability accompanies a\ncopy of the Program in return for a fee.\n\n                     END OF TERMS AND CONDITIONS\n\n            How to Apply These Terms to Your New Programs\n\n  If you develop a new program, and you want it to be of the greatest\npossible use to the public, the best way to achieve this is to make it\nfree software which everyone can redistribute and change under these terms.\n\n  To do so, attach the following notices to the program.  It is safest\nto attach them to the start of each source file to most effectively\nstate the exclusion of warranty; and each file should have at least\nthe \"copyright\" line and a pointer to where the full notice is found.\n\n    <one line to give the program's name and a brief idea of what it does.>\n    Copyright (C) <year>  <name of author>\n\n    This program is free software: you can redistribute it and/or modify\n    it under the terms of the GNU General Public License as published by\n    the Free Software Foundation, either version 3 of the License, or\n    (at your option) any later version.\n\n    This program is distributed in the hope that it will be useful,\n    but WITHOUT ANY WARRANTY; without even the implied warranty of\n    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n    GNU General Public License for more details.\n\n    You should have received a copy of the GNU General Public License\n    along with this program.  If not, see <https://www.gnu.org/licenses/>.\n\nAlso add information on how to contact you by electronic and paper mail.\n\n  If the program does terminal interaction, make it output a short\nnotice like this when it starts in an interactive mode:\n\n    <program>  Copyright (C) <year>  <name of author>\n    This program comes with ABSOLUTELY NO WARRANTY; for details type `show w'.\n    This is free software, and you are welcome to redistribute it\n    under certain conditions; type `show c' for details.\n\nThe hypothetical commands `show w' and `show c' should show the appropriate\nparts of the General Public License.  Of course, your program's commands\nmight be different; for a GUI interface, you would use an \"about box\".\n\n  You should also get your employer (if you work as a programmer) or school,\nif any, to sign a \"copyright disclaimer\" for the program, if necessary.\nFor more information on this, and how to apply and follow the GNU GPL, see\n<https://www.gnu.org/licenses/>.\n\n  The GNU General Public License does not permit incorporating your program\ninto proprietary programs.  If your program is a subroutine library, you\nmay consider it more useful to permit linking proprietary applications with\nthe library.  If this is what you want to do, use the GNU Lesser General\nPublic License instead of this License.  But first, please read\n<https://www.gnu.org/licenses/why-not-lgpl.html>.\n");
            break;
        }


        default: {
            runtimeError(FIXME, "Currently unimplemented instruction", in, currentInstruction);
        }
    }

    freeGroundInstruction(in);
    return createNoneGroundValue();
}
