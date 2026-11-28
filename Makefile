###############################################################################
## HashTree Benchmark Makefile (POSIX/MSYS style)
###############################################################################

TARGET      ?= ./hashtree_test

CXX          = g++
CFLAGS       = -std=gnu++17 -O2 -Wall -Iinclude -Itest

ABSL_MODULES = absl_hash absl_raw_hash_map
CFLAGS      += $(shell pkg-config --cflags $(ABSL_MODULES))
LIBS         = $(shell pkg-config --libs $(ABSL_MODULES))

# »щем исходники только в папке test
SRC_DIR      = test
OBJ_DIR     ?= obj/

SRC         ?= $(foreach src,$(SRC_DIR),$(wildcard $(src)/*.cpp))

###############################################################################
# Variables
###############################################################################
src2obj      = $(OBJ_DIR)$(patsubst %$(suffix $(1)),%.o,$(notdir $(1)))
OBJ         ?= $(foreach src,$(SRC),$(call src2obj,$(src)))

###############################################################################
# Rules
###############################################################################
define template_cpp
$(call src2obj,$(1)): $(1) | $(OBJ_DIR)
	@echo "# Compiling $(notdir $(1))"
	@$(CXX) $(CFLAGS) -c $$< -o $$@
endef

all: $(TARGET)

$(OBJ_DIR):
	@mkdir -p $@

$(foreach src,$(SRC),$(eval $(call template_cpp,$(src))))	

$(TARGET): $(OBJ) Makefile
	$(CXX) $(OBJ) -o $@ $(LIBS)

clean:
	-rm -rf $(OBJ_DIR) $(TARGET) $(TARGET).exe

run: $(TARGET)
	./$(TARGET)
