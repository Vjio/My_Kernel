# userland programs. `make shell` builds shell.elf, `make hello` builds hello.elf

CXX := clang++
LD  := ld
AS  := nasm

KERNEL := ../kernel
COMMON := ../common
BUILD  := build

# Freestanding kernel headers (<cstdint>, <cstddef>, <stdarg.h>, etc.).
# No host libc headers are allowed; run $(KERNEL)/get-deps to populate these.
C_HDRS   := $(KERNEL)/freestanding-c-hdrs/x86_64/include
CXX_HDRS := $(KERNEL)/freestanding-cxx-hdrs/x86_64/include

ifneq ($(MAKECMDGOALS),clean)
ifeq ($(wildcard $(CXX_HDRS)),)
$(error $(CXX_HDRS) not found. run $(KERNEL)/get-deps first)
endif
endif

INCLUDES := -I. -Ishell -Ishell/parser -I$(COMMON)/include

CXXFLAGS := -target x86_64-unknown-none-elf -std=gnu++20 \
            -nostdinc -isystem $(C_HDRS) -isystem $(CXX_HDRS) \
            -ffreestanding -fno-builtin \
            -fno-pic -fno-pie -fno-stack-protector \
            -fno-exceptions -fno-rtti \
            -mno-red-zone -mno-sse -mno-mmx -mno-80387 \
            -ffunction-sections -fdata-sections \
            -O2 -Wall -Wextra $(INCLUDES) -MMD -MP -DUSERLAND

ASFLAGS := -f elf64
LDFLAGS := -m elf_x86_64 -nostdlib -static -z max-page-size=4096 -z noexecstack --gc-sections -T linker.ld

# ---- shared objects ----
RUNTIME := $(BUILD)/crt0.o $(BUILD)/userland.o
LIBC    := $(BUILD)/libc/stdio.o $(BUILD)/libc/userland_heap.o

COMMON_SRCS := format.cpp string.cpp memory.cpp
COMMON_OBJS := $(patsubst %.cpp,$(BUILD)/common/%.o,$(COMMON_SRCS))

# ---- programs ----
SHELL_SRCS := $(wildcard shell/*.cpp shell/*/*.cpp)
SHELL_OBJS := $(patsubst %.cpp,$(BUILD)/%.o,$(SHELL_SRCS))
BASE_LIBS  := $(RUNTIME) $(LIBC) $(COMMON_OBJS) linker.ld

.PHONY: all shell hello clean
all: shell hello

shell: shell.elf
hello: hello.elf

shell.elf: $(SHELL_OBJS) $(BASE_LIBS)
	$(LD) $(LDFLAGS) $(RUNTIME) $(SHELL_OBJS) $(LIBC) $(COMMON_OBJS) -o $@

hello.elf: $(BUILD)/hello.o $(RUNTIME) linker.ld
	$(LD) $(LDFLAGS) $(RUNTIME) $(BUILD)/hello.o -o $@

$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/common/%.o: $(COMMON)/src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/%.o: %.asm
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $< -o $@

clean:
	rm -rf $(BUILD) *.elf *.o

DEPS := $(wildcard $(BUILD)/*/*.d $(BUILD)/*/*/*.d $(BUILD)/*.d)
-include $(DEPS)
