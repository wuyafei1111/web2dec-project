#include "input_stream.h"


void add_device(InputState *state) {
    state->udev = udev_new();
    state->mon = udev_monitor_new_from_netlink(state->udev, "udev");
    udev_monitor_filter_add_match_subsystem_devtype(state->mon, "input", NULL);
    udev_monitor_enable_receiving(state->mon);
    state->udev_fd = udev_monitor_get_fd(state->mon);

    DIR *dir = opendir("/dev/input/by-id/");
    if (dir) {
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            if (strstr(entry->d_name, "TOUCH") || strstr(entry->d_name, "Mouse") || strstr(entry->d_name, "Keyboard")) {
                // printf("%s\n", entry->d_name);

                char path[512];
                char real[128];
                snprintf(path, sizeof(path), "/dev/input/by-id/%s", entry->d_name);
                realpath(path, real); 
                // printf("%s\n", real);

                int exists = 0;
                for (int i = 0; i < 3; i++) {
                    if (state->devices[i].fd > 0 && strcmp(state->devices[i].devnode, real) == 0) {
                        exists = 1;
                        break;
                    }
                }

                if (!exists) {
                    int dev_type;
                    if (strstr(entry->d_name, "TOUCH") && strstr(entry->d_name, "-event-if00")) {
                        dev_type = DEV_TOUCH;
                        int fd = open(path, O_RDONLY | O_NONBLOCK);
                        state->devices[dev_type] = (InputDevice){.fd=fd,.type=dev_type}; strcpy(state->devices[dev_type].devnode,real);
                        printf("open touch, event: %s\n", state->devices[dev_type].devnode);
                    }
                    if (strstr(entry->d_name, "Mouse") && strstr(entry->d_name, "-mouse")) {
                        dev_type = DEV_MOUSE;
                        int fd = open(path, O_RDONLY | O_NONBLOCK);
                        state->devices[dev_type] = (InputDevice){.fd=fd,.type=dev_type}; strcpy(state->devices[dev_type].devnode,real);
                        printf("open mouse, event: %s\n", state->devices[dev_type].devnode);
                    }
                    if (strstr(entry->d_name, "Keyboard") && strstr(entry->d_name, "-kbd")) {
                        dev_type = DEV_KEYBD;
                        int fd = open(path, O_RDONLY | O_NONBLOCK);
                        ioctl(fd, EVIOCGRAB, 1);  // 让键盘只能在当前程序使用
                        state->devices[dev_type] = (InputDevice){.fd=fd,.type=dev_type}; strcpy(state->devices[dev_type].devnode,real);
                        printf("open keyboard, event: %s\n", state->devices[dev_type].devnode);
                    }
                }
            }
        }
        closedir(dir);
    }
}

int input_init(InputState *state) {
    add_device(state);
    
    state->touch_out[0] = 0x0D;  // 设备号
    state->touch_out[53] = 1;

    state->screen_width = 2560;
    state->screen_height = 1600;
    return 0;
}

int touch_input_event(InputState *state) {
    struct input_event ev;
    ssize_t n;
    static int btn_touch = 0;
    int idx_x = 0, idx_y = 0;
    while ((n = read(state->devices[DEV_TOUCH].fd, &ev, sizeof(ev))) > 0) {
        if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
            // 整个触控屏是否有按下，可选处理
            if(ev.value == 0){
                btn_touch = 0;
                memset(state->fingers, 0, sizeof(state->fingers));
                memset(state->touch_out, 0, sizeof(state->touch_out)-1);
                state->touch_out[0] = 0x0D;  // 设备号
                for (int i = 0; i < state->touch_out[53]; i++) 
                    state->fingers[i].active = 1;
            } else{
                btn_touch = 1;
            }
        } else if (ev.type == EV_ABS) {
            if (ev.code == ABS_MISC) {
                // 手指个数更新
                state->touch_out[53] = ev.value;  // 手指数
                for (int i = 0; i < state->touch_out[53]; i++) 
                    state->fingers[i].active = 1;
            } else if (ev.code == ABS_X) {
                // 你可能需要手指编号，这里用 ABS_MISC/手指数匹配
                state->fingers[idx_x].x = ev.value;
                idx_x++;
            } else if (ev.code == ABS_Y) {
                state->fingers[idx_y].y = ev.value;
                idx_y++;
            }
        } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
            // 每次 SYN_REPORT 填充数组
            if(idx_x == state->touch_out[53] && idx_y == state->touch_out[53] && btn_touch){
                for (int i = 0; i < state->touch_out[53]; i++) {
                    int base = 1 + i*5;
                    state->touch_out[base] = ((state->touch_out[53]-i) << 4) | (state->fingers[i].active & 0x0F);
                    uint16_t x_t = state->fingers[i].x * state->screen_width / 16383;
                    uint16_t y_t = state->fingers[i].y * state->screen_height / 9599;
                    state->touch_out[base+1] = x_t & 0xFF;
                    state->touch_out[base+2] = (x_t >> 8) & 0xFF;
                    state->touch_out[base+3] = y_t & 0xFF;
                    state->touch_out[base+4] = (y_t >> 8) & 0xFF;
                }
            }
            
            // 输出调试
            printf("Touch Data: ");
            for (int i = 0; i < 32; i++) printf("%02X ", state->touch_out[i]);
            printf("number: %02X idx_x %d idx_y %d btn_touch %d", state->touch_out[53], idx_x, idx_y, btn_touch);
            printf("\n");

            idx_x = 0; idx_y = 0; 
        }
    }
    return 0;
}

int mouse_input_event(InputState *state) {
    struct input_event ev;
    ssize_t n;
    while ((n = read(state->devices[DEV_MOUSE].fd, &ev, sizeof(ev))) > 0) {
        if (ev.type == EV_REL) {
            if (ev.code == REL_X) {
                state->mouse.abs_x += ev.value;
                if (state->mouse.abs_x < 0) state->mouse.abs_x = 0;
                if (state->mouse.abs_x >= state->screen_width)
                    state->mouse.abs_x = state->screen_width - 1;
            }
            if (ev.code == REL_Y) {
                state->mouse.abs_y += ev.value;
                if (state->mouse.abs_y < 0) state->mouse.abs_y = 0;
                if (state->mouse.abs_y >= state->screen_height)
                    state->mouse.abs_y = state->screen_height - 1;
            }
        }
        if (ev.type == EV_KEY) {
            if (ev.code == BTN_LEFT)  state->mouse.left  = ev.value;
            if (ev.code == BTN_RIGHT) state->mouse.right = ev.value;
        }
    }

    state->mouse_out[0] = state->mouse.left ? 1 : 0;
    state->mouse_out[1] = state->mouse.right ? 1 : 0;
    state->mouse_out[2] = state->mouse.abs_x & 0xFF;
    state->mouse_out[3] = (state->mouse.abs_x >> 8) & 0xFF;
    state->mouse_out[4] = state->mouse.abs_y & 0xFF;
    state->mouse_out[5] = (state->mouse.abs_y >> 8) & 0xFF;
    printf("Mouse Data: ");
    for (int i = 0; i < 6; i++) printf("%02X ", state->mouse_out[i]);
    printf("\n");

    return 0;
}

int keyboard_input_event(InputState *state) {
    struct input_event ev;
    ssize_t n;

    while ((n = read(state->devices[DEV_KEYBD].fd, &ev, sizeof(ev))) > 0) {
        if (ev.type == EV_KEY) {
            if (ev.value == 1) {
                state->keyboard.press_type = ev.value;
                state->keyboard.key_code = ev.code;
            } else if (ev.value == 0) {
                state->keyboard.press_type = ev.value;
                state->keyboard.key_code = ev.code;
            } else if (ev.value == 2) {
                state->keyboard.press_type = ev.value;
                state->keyboard.key_code = ev.code;
            }
        }
    }
    state->keyboard_out[0] = state->keyboard.press_type & 0xFF;
    state->keyboard_out[1] = state->keyboard.key_code & 0xFF;
    state->keyboard_out[2] = (state->keyboard.key_code >> 8) & 0xFF;
    printf("keyboard Data: ");
    for (int i = 0; i < 3; i++) printf("%02X ", state->keyboard_out[i]);
    printf("\n");

    return 0;
}



void handle_event(InputState *state, int type) {
    switch (type) {
        case DEV_TOUCH:
            touch_input_event(state);
            break;
        case DEV_MOUSE:
            mouse_input_event(state);
            break;
        case DEV_KEYBD:
            keyboard_input_event(state);
            break;
    }
}

// 关闭设备
void remove_device(InputState *state, const char *name) {
    char path[512];
    snprintf(path, sizeof(path), "/dev/input/%s", name);

    for (int i = 0; i < 3; i++) {
        if (state->devices[i].fd > 0 && strcmp(state->devices[i].devnode, path) == 0) {
            if(i == DEV_KEYBD) {
                ioctl(state->devices[i].fd, EVIOCGRAB, 0);
                printf("EVIOCGRAB stop %s\n", state->devices[i].devnode);
            }
            close(state->devices[i].fd);
            state->devices[i].fd = -1;
            printf("Closed %s\n", state->devices[i].devnode);
        }
    }
}

int input_stream(InputState *state){
    struct pollfd pfds[MAX_INPUT_DEVICES + 1];
    pfds[0].fd = state->udev_fd;
    pfds[0].events = POLLIN;
    int nfds = 1;

    for (int i = 0; i < MAX_INPUT_DEVICES; i++) {
        if (state->devices[i].fd > 0) {
            pfds[nfds].fd = state->devices[i].fd;
            pfds[nfds].events = POLLIN;
            nfds++;
        }
    }
    int ret = poll(pfds, nfds, -1);
    if (ret > 0) {
        // printf("have event\n");
        // udev 热插拔事件
        if (pfds[0].revents & POLLIN) {
            struct udev_device *dev = udev_monitor_receive_device(state->mon);
            const char *action = udev_device_get_action(dev);
            const char *name = udev_device_get_sysname(dev);
            if (strcmp(action, "add") == 0) add_device(state);
            if (strcmp(action, "remove") == 0) remove_device(state, name);
            udev_device_unref(dev);
        }

        // input_event 处理
        int idx = 1;
        for (int i = 0; i < MAX_INPUT_DEVICES; i++) {
            if (state->devices[i].fd > 0 && (pfds[idx].revents & POLLIN)) {
                handle_event(state, i);
            }
            if (state->devices[i].fd > 0) idx++;
        }
    }
    return 0;
}












