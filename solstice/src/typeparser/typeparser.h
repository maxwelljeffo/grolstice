#ifndef TYPEPARSER_H
#define TYPEPARSER_H

#include "../lexer/SolsToken.h"
#include "../include/error.h"

// Scans a SolsTokens and identifies type signatures, like fun(int) string.
// These are then converted into a single STT_TYPE token.
ResultType(SolsTokens, charptr) addTypeInfo(SolsTokens* in);

#endif
