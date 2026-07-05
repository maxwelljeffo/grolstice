#include "SolsLiteral.h"
#include <stdarg.h>
#include <string.h>
#include <inttypes.h>
#include <stdio.h>

ResultType(SolsLiteral, charptr) createSolsLiteral(SolsLiteralType type, ...) {
    va_list args;
    va_start(args, type);
    SolsLiteral literal = {
        .type = type
    };
    switch (type) {
        case SLT_INT: {
            literal.as.intv = va_arg(args, int64_t);
            break;
        }
        case SLT_DOUBLE: {
            literal.as.doublev = va_arg(args, double);
            break;
        }
        case SLT_BOOL: {
            literal.as.boolv = (bool) va_arg(args, int);
            break;
        }
        case SLT_CHAR: {
            literal.as.charv = (char) va_arg(args, int);
            break;
        }
        case SLT_STRING: {
            char* input = va_arg(args, char*);
            if (input == NULL) {
                va_end(args);
                return Error(SolsLiteral, charptr, "Unexpected NULL value (in createSolsLiteral() function)");
            }
            literal.as.stringv = malloc(strlen(input) + 1);
            if (literal.as.stringv == NULL) {
                va_end(args);
                return Error(SolsLiteral, charptr, "Couldn't allocate memory (in createSolsLiteral() function)");
            }
            strcpy(literal.as.stringv, input);
            break;
        }
    }
    va_end(args);
    return Success(SolsLiteral, charptr, literal);
}

void freeSolsLiteral(SolsLiteral* lit) {
    if (lit->type == SLT_STRING && lit->as.stringv != NULL) {
        free(lit->as.stringv);
    }
}

void printSolsLiteral(SolsLiteral* lit) {
    switch (lit->type) {
        case SLT_INT: {
            printf("%" PRId64, lit->as.intv);
            break;
        }
        case SLT_DOUBLE: {
            printf("%f", lit->as.doublev);
            break;
        }
        case SLT_STRING: {
            printf("%s", lit->as.stringv);
            break;
        }
        case SLT_BOOL: {
            printf(lit->as.boolv ? "true" : "false");
            break;
        }
        case SLT_CHAR: {
            printf("%c", lit->as.charv);
            break;
        }
    }
}
