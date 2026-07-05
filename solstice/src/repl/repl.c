#include "repl.h"
#include "../lexer/lexer.h"
#include "../typeparser/typeparser.h"
#include "../parser/parser.h"
#include "../codegen/codegen.h"
#include "../linenoise/linenoise.h"
#include "../include/estr.h"
#include <groundvm.h>
#include <stdio.h>

GroundValue interpretGroundProgram(GroundProgram* program, GroundScope* scope);
void printGroundValue(GroundValue* value);

void solsticeRepl() {

    SolsScope scope = {
        .variables = NULL,
        .tmpCounter = 0,
        .returnType = createSolsType(STT_INT).as.success
    };

    GroundVariable* variables = NULL;
    GroundLabel* labels = NULL;
    GroundCatch* catches = NULL;

    GroundScope gscope = {
        .variables = &variables,
        .labels = &labels,
        .catches = &catches
    };

    for (;;) {

        Estr toRun = CREATE_ESTR("");

        int curlyCount = 0;
        int bracketCount = 0;
        int squareCount = 0;

        for (;;) {
            char* line = linenoise("sols > ");

            if (line == NULL) {
                continue;
            }

            APPEND_ESTR(toRun, line);

            size_t lineLen = strlen(line);
            for (size_t i = 0; i < lineLen; i++) {
                switch (line[i]) {
                    case '{': {
                        curlyCount++;
                        break;
                    }
                    case '}': {
                        curlyCount--;
                        break;
                    }
                    case '(': {
                        bracketCount++;
                        break;
                    }
                    case ')': {
                        bracketCount--;
                        break;
                    }
                    case '[': {
                        squareCount++;
                        break;
                    }
                    case ']': {
                        squareCount--;
                        break;
                    }
                }
            }

            linenoiseFree(line);

            if (curlyCount == 0 && bracketCount == 0 && squareCount == 0) {
                break;
            }

            if (curlyCount < 0 || bracketCount < 0 || squareCount < 0) {
                DESTROY_ESTR(toRun);
                toRun = CREATE_ESTR("");
                printf("You've got some extra closing brackets :(\n");
            }

        }

        linenoiseHistoryAdd(toRun.str);

        if (toRun.str[0] == '.') {
            // In-built command
            if (strcmp(toRun.str, ".exit") == 0) {
                return;
            }

            continue;
        }

        ResultType(SolsLexer, charptr) lexer = createLexer(toRun.str);
        if (lexer.error) {
            printf("Error while creating lexer: %s", lexer.as.error);
            continue;
        }
        ResultType(Nothing, charptr) lexed = lex(&lexer.as.success);
        if (lexed.error) {
            printf("%s\n", lexed.as.error);
            continue;
        }

        // Detect and parse types
        ResultType(SolsTokens, charptr) typed = addTypeInfo(&lexer.as.success.output);
        if (typed.error) {
            printf("%s\n", typed.as.error);
            continue;
        }

        // Parse file
        ResultType(SolsParser, charptr) parser = createSolsParser(&typed.as.success);
        if (parser.error) {
            printf("Error while creating parser: %s\n", parser.as.error);
            continue;
        }
        ResultType(Nothing, charptr) parsed = parse(&parser.as.success);
        if (parsed.error) {
            printf("%s\n", parsed.as.error);
            continue;
        }

        // Do codegen on root node
        ResultType(GroundProgram, charptr) codegen = generateCode(&parser.as.success.output, &scope);
        if (codegen.error) {
            printf("%s\n", codegen.as.error);
            continue;
        }

        GroundValue retval = interpretGroundProgram(&codegen.as.success, &gscope);

        SolsNode* currentParent = parser.as.success.currentParent;

        if (retval.type != NONE) {
            printf("\n");
            printGroundValue(&retval);
        } 
        if (currentParent->children.count > 0) {
            SolsNode* lastNode = &currentParent->children.at[currentParent->children.count - 1];

            GroundArg arg = lastNode->accessArg;

            if (arg.type == VALUE) {
                if (arg.value.value.type != NONE) {
                    printf("\n");
                    printGroundValue(&arg.value.value);
                }
            } else {
                GroundVariable* variable = groundFindVariable(&gscope, arg.value.refName);
                if (variable != NULL) {
                    printf("\n");
                    printGroundValue(&variable->value);
                }
            }

        }

        DESTROY_ESTR(toRun);


    }
}
