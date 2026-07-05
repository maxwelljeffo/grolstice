#include "lexer/SolsType.h"
#include "lexer/lexer.h"
#include "repl/repl.h"
#include "typeparser/typeparser.h"
#include "parser/parser.h"
#include "codegen/codegen.h"
#include "include/error.h"
#include "include/estr.h"

#include <stdio.h>
#include <unistd.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <libgen.h>
#endif
#include <groundvm.h>

extern bool groundDisableTypeChecking;

char* fileDir = NULL;

typedef enum SolsAction {
    SA_PRINT, SA_EXEC, SA_BYTECODE, SA_COMPILE, SA_EXIT, SA_EXITOK
} SolsAction;

typedef struct Args {
    SolsAction action;
    char* inputFile;
    char* outputFile;
} Args;

Args parseArgs(int argc, char** argv) {
    Args args = {
        .action = SA_EXEC,
        .inputFile = NULL,
        .outputFile = NULL
    };
    for (int i = 0; i < argc; i++) {
        if (strcmp("-h", argv[i]) == 0 || strcmp("--help", argv[i]) == 0) {
            printf("Solstice programming language\n");
            printf("Usage: %s <file> [-h] [--help] [-p] [--print] [-b <file>] [--bytecode <file>] [-c <file>] [--compile <file>]\n", argv[0]);
            printf("Args:\n");
            printf("  <file>:                         Solstice source file\n");
            printf("  -h or --help:                   Prints this help message and exits\n");
            printf("  -p or --print:                  Prints textual version of Ground bytecode to console\n");
            printf("  -b <file> or --bytecode <file>: Generates Ground bytecode (.grbc) and saves it to the provided filename\n");
            printf("  -c <file> or --compile <file>:  Compiles Ground to Linux x86_64 assembly, outputs a binary to the provided filename (experimental)\n");
            printf("  If no extra arguments are provided, the generated Ground bytecode will be executed.\n");
            args.action = SA_EXIT;
            return args;
        }
        else if (strcmp("-p", argv[i]) == 0 || strcmp("--print", argv[i]) == 0) {
            args.action = SA_PRINT;
        }
        else if (strcmp("-b", argv[i]) == 0 || strcmp("--bytecode", argv[i]) == 0) {
            if (args.action != SA_EXEC) {
                printf("Expecting only one action\n");
                args.action = SA_EXIT;
                return args;
            }
            args.action = SA_BYTECODE;
            if (i + 1 >= argc) {
                printf("Expecting file name after %s\n", argv[i]);
                args.action = SA_EXIT;
                return args;
            }
            i++;
            args.outputFile = argv[i]; 
        }
        else if (strcmp("-c", argv[i]) == 0 || strcmp("--compile", argv[i]) == 0) {
            if (args.action != SA_EXEC) {
                printf("Expecting only one action\n");
                args.action = SA_EXIT;
                return args;
            }
            args.action = SA_COMPILE;
            if (i + 1 >= argc) {
                printf("Expecting file name after %s\n", argv[i]);
                args.action = SA_EXIT;
                return args;
            }
            i++;
            args.outputFile = argv[i]; 
        }
        else {
            args.inputFile = argv[i];
        }
    }

    if (args.inputFile == NULL) {
        printf("Usage: %s <file> [-h] [--help] [-p] [--print] [-b <file>] [--bytecode <file>] [-c <file>] [--compile <file>]\n", argv[0]);
        args.action = SA_EXIT;
        return args;
    }

    return args;
}

// Use ground's getFileContents
char* getFileContents(const char* filename);

int main(int argc, char** argv) {
    groundDisableTypeChecking = true;

    if (argc == 1) {
        solsticeRepl();
        exit(0);
    }

    Args args = parseArgs(argc, argv);

    if (args.action == SA_EXIT) {
        return 1;
    }
    if (args.action == SA_EXITOK) {
        return 0;
    }

#ifdef _WIN32
    fileDir = NULL;
#else
    {
        char tmp[FILENAME_MAX];
        char pwd[FILENAME_MAX];
        getcwd(pwd, sizeof(pwd));
        snprintf(tmp, FILENAME_MAX, "%s/%s", pwd, args.inputFile);
        fileDir = dirname(tmp);
    }
#endif
    char* fileContents = getFileContents(args.inputFile);

    if (fileContents == NULL) {
        printf("Couldn't read that file :(\n");
        return 1;
    }

    // Lex file
    ResultType(SolsLexer, charptr) lexer = createLexer(fileContents);
    if (lexer.error) {
        printf("Error while creating lexer: %s", lexer.as.error);
        return 1;
    }
    ResultType(Nothing, charptr) lexed = lex(&lexer.as.success);
    if (lexed.error) {
        printf("%s\n", lexed.as.error);
        return 1;
    }

    // Detect and parse types
    ResultType(SolsTokens, charptr) typed = addTypeInfo(&lexer.as.success.output);
    if (typed.error) {
        printf("%s\n", typed.as.error);
        return 1;
    }

    // Parse file
    ResultType(SolsParser, charptr) parser = createSolsParser(&typed.as.success);
    if (parser.error) {
        printf("Error while creating parser: %s\n", parser.as.error);
        return 1;
    }
    ResultType(Nothing, charptr) parsed = parse(&parser.as.success);
    if (parsed.error) {
        printf("%s\n", parsed.as.error);
        return 1;
    }

    SolsScope scope = {
        .variables = NULL,
        .tmpCounter = 0,
        .returnType = createSolsType(STT_INT).as.success
    };

    // Do codegen on root node
    ResultType(GroundProgram, charptr) codegen = generateCode(&parser.as.success.output, &scope);
    if (codegen.error) {
        printf("%s\n", codegen.as.error);
        return 1;
    }

    switch (args.action) {
        case SA_PRINT: {
            groundPrintProgram(&codegen.as.success);
            break;
        }
        case SA_EXEC: {
            GroundValue retval = groundRunProgram(&codegen.as.success);
            if (retval.type == INT) {
                return retval.data.intVal;
            } else {
                return 0;
            }
            break;
        }
        case SA_BYTECODE: {
            serializeProgramToFile(args.outputFile, &codegen.as.success);
            break;
        }
        case SA_COMPILE: {
            char* compiled = groundCompileProgram(&codegen.as.success);

            // Make work directory
            Estr dir = CREATE_ESTR(".solsbuild_");
            APPEND_ESTR(dir, args.outputFile);

            #ifdef _WIN32
            int dirstatus = _mkdir(estr.str);
            #else
            int dirstatus = mkdir(dir.str, 0755);
            #endif
            if (dirstatus != 0) {
                printf("Couldn't create temporary work directory\n");
                return 1;
            }

            // Write generated asm to .s
            Estr tmpasm = CREATE_ESTR(dir.str);
            APPEND_ESTR(tmpasm, "/generated.s");

            FILE* file = fopen(tmpasm.str, "w");
            if (file == NULL) {
                printf("Couldn't write to temporary assembly file");
            }
            fprintf(file, "%s", compiled);
            fclose(file);

            // Assemble with nasm
            Estr nasmcmd = CREATE_ESTR("nasm -f elf64 -o ");
            APPEND_ESTR(nasmcmd, dir.str);
            APPEND_ESTR(nasmcmd, "/generated.o ");
            APPEND_ESTR(nasmcmd, tmpasm.str);

            int nasmstatus = system(nasmcmd.str);
            if (nasmstatus != 0) {
                printf("command \"%s\" exited with code %d\n", nasmcmd.str, nasmstatus);
                return 1;
            }

            // Link with ld 
            Estr ldcmd = CREATE_ESTR("ld -o ");
            APPEND_ESTR(ldcmd, args.outputFile);
            APPEND_ESTR(ldcmd, " ");
            APPEND_ESTR(ldcmd, dir.str);
            APPEND_ESTR(ldcmd, "/generated.o");

            int ldstatus = system(ldcmd.str);
            if (ldstatus != 0) {
                printf("command \"%s\" exited with code %d\n", ldcmd.str, ldstatus);
                return 1;
            }

            // Yay we compiled it
            break;
        }
    }

    return 0;
}
