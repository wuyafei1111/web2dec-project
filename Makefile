# Makefile

# 编译器
CC  := gcc
CXX := g++
LD  := g++
DEBUG_FLAGS := -g

# 编译选项
CFLAGS := -Wall -Iinc -Iinc/mpp_inc/inc -Iinc/mpp_inc/osal/inc -Iinc/mpp_inc/utils -I/usr/include/libdrm $(DEBUG_FLAGS)
CXXFLAGS := -I/usr/include/opus $(CFLAGS)
CCFLAGS := -Iinc -Iinc/webrtc_inc/src/include -Iinc/webrtc_inc/open-source/include \
			-I/usr/include/jsoncpp  $(DEBUG_FLAGS)

# 链接选项
LDFLAGS := -Llib/webrtc_lib/build \
          -Llib/webrtc_lib/open-source/lib

# 需要链接的库
LDLIBS := lib/librockchip_mpp.a -lpthread -lm -ldrm -lopus -logg -lasound -ludev\
		-lkvsWebrtcClient -lkvsWebrtcSignalingClient -ljsoncpp -lwebsockets

SRC_DIR := decode
OBJ_DIR := obj

# 源文件
C_SRCS := $(wildcard $(SRC_DIR)/*.c)
CPP_SRCS := $(wildcard $(SRC_DIR)/*.cpp)
CC_SRCS := main.cc $(wildcard signaling/*.cc) $(wildcard webrtc/*.cc)
SRCS := $(C_SRCS) $(CPP_SRCS) $(CC_SRCS)

# 目标文件
OBJS := $(patsubst %.c,   $(OBJ_DIR)/%.o, $(C_SRCS)) \
        $(patsubst %.cpp, $(OBJ_DIR)/%.o, $(CPP_SRCS)) \
        $(patsubst %.cc,  $(OBJ_DIR)/%.o, $(CC_SRCS))

# 最终可执行文件名
BIN := app

# 默认目标
all: $(BIN)

# 链接可执行文件
$(BIN): $(OBJS)
	$(LD) -o $@ $^ $(LDFLAGS) $(LDLIBS)

# 编译 C
$(OBJ_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# 编译 C++
$(OBJ_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# 编译 CC
$(OBJ_DIR)/%.o: %.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CCFLAGS) -c $< -o $@

# 运行
run: $(BIN)
	sudo LD_LIBRARY_PATH=lib/webrtc_lib/build:lib/webrtc_lib/open-source/lib ./$(BIN)

gdb: $(BIN)
	LD_LIBRARY_PATH=lib/webrtc_lib/build:lib/webrtc_lib/open-source/lib gdb ./$(BIN)

valgrind: $(BIN)
	LD_LIBRARY_PATH=lib/webrtc_lib/build:lib/webrtc_lib/open-source/lib \
	valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes ./$(BIN)

# 清理
clean:
	rm -rf $(BIN) $(OBJ_DIR)
.PHONY: all clean run gdb