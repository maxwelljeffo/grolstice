#include "SolsScope.h"

#include "../include/uthash.h"
#include "../lexer/SolsType.h"

void addVariableToScope(SolsScope* scope, const char* name, SolsType type) {
    SolsVariable* s = malloc(sizeof(SolsVariable));

    strncpy(s->id, name, sizeof(s->id) - 1);
    s->id[sizeof(s->id) - 1] = '\0';

    s->typeinfo = ({
        ResultType(SolsType, charptr) _result = copySolsType(&type);
        if (_result.error) {
            return;
        }
        _result.as.success;
    });

    HASH_ADD_STR(scope->variables, id, s);
}

SolsVariable* findSolsVariable(SolsScope* scope, const char* name) {
    if (scope == NULL || scope->variables == NULL || name == NULL) {
        return NULL;
    }
    SolsVariable* s;
    HASH_FIND_STR(scope->variables, name, s);
    return s;
}

SolsScope copySolsScope(SolsScope* scope) {
    SolsScope newScope = {
        .variables = NULL,
        .tmpCounter = scope->tmpCounter,
        .returnType = scope->returnType
    };

    SolsVariable *var, *tmp;

    HASH_ITER(hh, scope->variables, var, tmp) {
        addVariableToScope(&newScope, var->id, var->typeinfo);
    }

    return newScope;
}

void destroySolsScope(SolsScope* scope) {
    SolsVariable *var, *tmp;

    HASH_ITER(hh, scope->variables, var, tmp) {
        HASH_DEL(scope->variables, var);
        free(var);
    }
}
