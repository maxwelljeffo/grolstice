CXX = gcc

GROUND_STATIC = /usr/local/lib/libgroundvm.a
GROUND_INCLUDE = /usr/local/include/

CXXFLAGS = -I$(GROUND_INCLUDE) -Wall -Wextra -pedantic -ggdb
LDFLAGS = -lgroundvm

BUILD_DIR = build
SRC_DIR = src
LIBS_DIR = libs

PREFIX ?= /usr/local
BINDIR = $(PREFIX)/bin
LIBDIR = /usr/lib

SRCS = $(SRC_DIR)/main.c $(SRC_DIR)/codegen/SolsScope.c $(SRC_DIR)/codegen/codegen.c $(SRC_DIR)/lexer/SolsLiteral.c $(SRC_DIR)/lexer/SolsToken.c $(SRC_DIR)/lexer/SolsType.c $(SRC_DIR)/lexer/lexer.c $(SRC_DIR)/parser/SolsNode.c $(SRC_DIR)/parser/parser.c $(SRC_DIR)/typeparser/typeparser.c $(SRC_DIR)/interactive/interactive.c $(SRC_DIR)/repl/repl.c $(SRC_DIR)/linenoise/linenoise.c
OBJS = $(patsubst $(SRC_DIR)/%.c, $(BUILD_DIR)/%.o, $(SRCS))
TARGET = solstice

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(OBJS) -o $(TARGET) $(LDFLAGS)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

install: $(TARGET)
	mkdir -p /usr/lib/solstice
	install -d $(BINDIR)
	install -m 755 $(TARGET) $(BINDIR)/$(TARGET)
	install -d $(LIBDIR)
	cp -r libs/* $(LIBDIR)/solstice

static: $(OBJS)
	$(CXX) $(OBJS) $(GROUND_STATIC) -o $(TARGET)

$(BUILD_DIR)/solstice.tar.gz: $(TARGET) $(LIBS_DIR)
	mkdir -p $(BUILD_DIR)/pkg/bin $(BUILD_DIR)/pkg/lib/
	cp $(TARGET) $(BUILD_DIR)/pkg/bin/solstice
	cp -r $(LIBS_DIR) $(BUILD_DIR)/pkg/lib/solstice
	tar -czvf $(BUILD_DIR)/solstice.tar.gz $(BUILD_DIR)/pkg

package: $(BUILD_DIR)/solstice.tar.gz

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR) $(BUILD_DIR)/codegen $(BUILD_DIR)/lexer $(BUILD_DIR)/parser $(BUILD_DIR)/typeparser $(BUILD_DIR)/interactive $(BUILD_DIR)/repl $(BUILD_DIR)/linenoise

clean:
	rm -rf $(BUILD_DIR) $(TARGET)

run: $(TARGET)
	./$(TARGET)

.PHONY: all clean run
