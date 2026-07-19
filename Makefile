# Note: for multicore compilation:  make -j 10

# Compiler
CC = clang++

# Compiler flags
# -g and -O0 are for debugging
# Using C++17 rather than 20 for wider compatibility
CFLAGS = -std=c++17 \
  -Wall -Wextra \
	-I./src -I./src/lib \
  -Wno-unused-function \
	-Wno-unused-parameter \
	-Wno-unused-variable \
	-g -O1
	#-g -O0

# Directories
SRCDIR = ./src
OBJDIR = ./build

# Base source files (utility and ATRAC files)
define BASE_SRC
$(wildcard $(SRCDIR)/io/*.cpp) \
$(wildcard $(SRCDIR)/util/*.cpp) \
$(wildcard $(SRCDIR)/dsp/*.cpp) \
$(wildcard $(SRCDIR)/atrac/*.cpp) \
$(wildcard $(SRCDIR)/evaluation/*.cpp)
endef

# Target-specific source files
DECODER_SRC = $(SRCDIR)/main_decoder.cpp $(BASE_SRC)
DECODER_OBJ = $(DECODER_SRC:$(SRCDIR)/%.cpp=$(OBJDIR)/%.o)
DECODER_TARGET = decoder

ENCODER_SRC = $(SRCDIR)/main_encoder.cpp \
	$(wildcard $(SRCDIR)/encoder2/*.cpp) \
	$(BASE_SRC)
ENCODER_OBJ = $(ENCODER_SRC:$(SRCDIR)/%.cpp=$(OBJDIR)/%.o)
ENCODER_TARGET = encoder

TEST_SRC = $(SRCDIR)/main_test.cpp $(BASE_SRC) $(wildcard $(SRCDIR)/tests/*.cpp)
TEST_OBJ = $(TEST_SRC:$(SRCDIR)/%.cpp=$(OBJDIR)/%.o)
TEST_TARGET = test

COMPARE_SRC = $(SRCDIR)/main_compare.cpp $(BASE_SRC)
COMPARE_OBJ = $(COMPARE_SRC:$(SRCDIR)/%.cpp=$(OBJDIR)/%.o)
COMPARE_TARGET = compare

# Default target
all: $(TEST_TARGET) $(DECODER_TARGET) $(ENCODER_TARGET) $(COMPARE_TARGET)

# Build rules
decoder: $(DECODER_OBJ)
	@echo "Linking $(DECODER_TARGET) ..."
	$(CC) $(CFLAGS) -o $@ $^

encoder: $(ENCODER_OBJ)
	@echo "Linking $(ENCODER_TARGET) ..."
	$(CC) $(CFLAGS) -o $@ $^

test: $(TEST_OBJ)
	@echo "Linking $(TEST_TARGET) ..."
	$(CC) $(CFLAGS) -o $@ $^

compare: $(COMPARE_OBJ)
	@echo "Linking $(COMPARE_TARGET) ..."
	$(CC) $(CFLAGS) -o $@ $^

# Rule to compile source files into object files
$(OBJDIR)/%.o: $(SRCDIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# Clean up build files
clean:
	rm -rf $(OBJDIR) $(TEST_TARGET) $(DECODER_TARGET) $(ENCODER_TARGET) $(COMPARE_TARGET)

# Phony targets
.PHONY: all clean test
