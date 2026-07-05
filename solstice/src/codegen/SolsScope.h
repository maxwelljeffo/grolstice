#ifndef SOLSSCOPE_H
#define SOLSSCOPE_H

#include "../include/uthash.h"
#include "../lexer/SolsType.h"

// Stores type information for variables in a UTHash table.
typedef struct SolsVariable {
    char id[256];
    UT_hash_handle hh;
    SolsType typeinfo;
} SolsVariable;

typedef struct SolsScope {
    SolsVariable* variables;    
    size_t tmpCounter;
    SolsType returnType;
} SolsScope;

// Adds a variable to the SolsScope.
void addVariableToScope(SolsScope* scope, const char* name, SolsType type);

// Finds a variable in the SolsScope.
SolsVariable* findSolsVariable(SolsScope* scope, const char* name);

// Deep copies a SolsScope, usually for being inside a code block
SolsScope copySolsScope(SolsScope* scope);

// Destroys everything in the SolsScope
void destroySolsScope(SolsScope* scope);

#endif
