#include "interactive.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

Interactive createInteractive() {
    return (Interactive) {
        .callbacks.at = malloc(sizeof(InteractiveCallback) * 16),
        .callbacks.capacity = 16,
        .callbacks.size = 0
    };
}

void addCallback(Interactive* interactive, int (*function)(size_t, char**, void*), char* name) {
    if (interactive->callbacks.size + 1 >= interactive->callbacks.capacity) {
        interactive->callbacks.at = realloc(interactive->callbacks.at, (interactive->callbacks.capacity * 2) * sizeof(InteractiveCallback));
        interactive->callbacks.capacity *= 2;
    }

    interactive->callbacks.at[interactive->callbacks.size].function = function;
    interactive->callbacks.at[interactive->callbacks.size].name = name;
    interactive->callbacks.size++;

}

typedef struct InteractiveCommand {
    char* command;
    size_t argc;
    size_t capacity;
    char** argv;
} InteractiveCommand;

static inline InteractiveCommand parseInteractiveCommand(char* input) {
    InteractiveCommand command = {
        .command = malloc(sizeof(char*) * 16),
        .argc = 0,
        .capacity = 16,
        .argv = malloc(sizeof(char*) * 16)
    };
    for (size_t i = 0; i < command.capacity; i++) {
        command.argv[i] = malloc(sizeof(char) * 64);
    }
    size_t len = strlen(input);
    char** currentBuf = &command.command;
    size_t currentLen = 0;
    for (size_t i = 0; i < len; i++) {
        if (input[i] == '\n') break;
        if (input[i] == ' ' || currentLen == 63) {
            if (command.argc + 1 >= command.capacity) {
                command.capacity *= 2;
                command.argv = realloc(command.argv, command.capacity * sizeof(char**));
            }
            currentBuf = &command.argv[command.argc];
            command.argc++;
        } else {
            currentBuf[currentLen][i] = input[i];
        }
    }
    return command;
}

void runInteractive(Interactive* interactive, void* ctx) {
    for (;;) {
        char buf[512];
        printf("> ");
        fgets(buf, sizeof(buf), stdin);
        InteractiveCommand command = parseInteractiveCommand(buf);
        if (strcmp(command.command, "exit") == 0) {
            break;
        }
        for (size_t i = 0; i < interactive->callbacks.size; i++) {
            if (strcmp(command.command, interactive->callbacks.at[i].name) == 0) {
                interactive->callbacks.at[i].function(command.argc, command.argv, ctx);
            }
        }
    }
}
