#pragma once
#include <linux/input.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <dirent.h>
#include <poll.h>
#include <libudev.h>
#include <linux/input.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <stdlib.h>   
#include <limits.h>   

#define DEV_TOUCH  0
#define DEV_MOUSE  1
#define DEV_KEYBD  2
#define MAX_INPUT_DEVICES 3

typedef struct {
    int active;  // 1 按下, 0 抬起
    int x;
    int y;
} Finger;

typedef struct {
    int abs_x;
    int abs_y;
    int left;   // 0 or 1
    int right;  // 0 or 1
} Mouse;

typedef struct {
    int press_type;
    int key_code;
} Keyboard;

typedef struct {
    char devnode[64];  // /dev/input/eventX
    int fd;            // 对应的文件描述符
    int type;          // 0=TOUCH,1=MOUSE,2=KEYBOARD
} InputDevice;

typedef struct {
    InputDevice devices[3];
    struct udev *udev;
    struct udev_monitor *mon;
    int udev_fd;

    uint8_t touch_out[54];
    Finger fingers[10];
    Mouse mouse;
    uint8_t mouse_out[6];
    Keyboard keyboard;
    uint8_t keyboard_out[3];

    int screen_width;
    int screen_height;
} InputState;

int input_init(InputState *state);
int mouse_input_event(InputState *state);
int touch_input_event(InputState *state);


void add_device(InputState *state);
void handle_event(InputState *state, int type);
void remove_device(InputState *state, const char *name);
int input_stream(InputState *state);