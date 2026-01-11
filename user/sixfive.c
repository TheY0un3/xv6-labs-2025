#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/fcntl.h"

const char *separators = " -\r\t\n./,";

int is_separator(char c) {
    for (int i = 0; separators[i] != '\0'; i++) {
        if (separators[i] == c) {
            return 1;
        }
    }
    return 0;
}

int string_to_int(char *str, int len) {
    int num = 0;
    for (int i = 0; i < len; i++) {
        if (str[i] >= '0' && str[i] <= '9') {
            num = num * 10 + (str[i] - '0');
        }
    }
    return num;
}

void process_file(int fd) {
    char buffer[1024];
    char num_str[32];  // 存储当前正在读取的数字字符串
    int num_pos = 0;
    int n;
    
    while ((n = read(fd, buffer, sizeof(buffer))) > 0) {
        for (int i = 0; i < n; i++) {
            char c = buffer[i];
            if (c >= '0' && c <= '9') {
                if (num_pos < sizeof(num_str) - 1) {
                    num_str[num_pos++] = c;
                }
            } else if (is_separator(c)) {
                if (num_pos > 0) {
                    num_str[num_pos] = '\0';  // 结束字符串
                    int num = string_to_int(num_str, num_pos);
                    if (num % 5 == 0 || num % 6 == 0) {
                        printf("%d\n", num);
                    }
                    num_pos = 0;
                }
            } else {
                if (num_pos > 0) {
                    num_pos = 0;
                }
            }
        }
    }
    if (num_pos > 0) {
        num_str[num_pos] = '\0';
        int num = string_to_int(num_str, num_pos);
        if (num % 5 == 0 || num % 6 == 0) {
            printf("%d\n", num);
        }
    }
}

int main(int argc, char *argv[]) {
    if (argc < 2) {
        process_file(0);
    } else {
        for (int i = 1; i < argc; i++) {
            int fd = open(argv[i], O_RDONLY);
            if (fd < 0) {
                fprintf(2, "sixfive: cannot open %s\n", argv[i]);
                continue;
            }
            process_file(fd);
            close(fd);
        }
    }
    
    exit(0);
}