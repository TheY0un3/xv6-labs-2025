#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/fs.h"
#include "kernel/fcntl.h"

void execute_command(char *filename, char **cmd_args, int cmd_argc) {
    int pid;
    char *args[cmd_argc + 2];
    for (int i = 0; i < cmd_argc; i++) {
        args[i] = cmd_args[i];
    }
    args[cmd_argc] = filename;
    args[cmd_argc + 1] = 0;
    
    pid = fork();
    if (pid == 0) {
        exec(args[0], args);
        fprintf(2, "find: exec failed\n");
        exit(1);
    } else if (pid > 0) {
        wait(0);
    } else {
        fprintf(2, "find: fork failed\n");
    }
}

void find(char *path, char *target_name, char **cmd_args, int cmd_argc) {
    char buf[512];
    char *p;
    int fd;
    struct dirent de;
    struct stat st;
    
    if ((fd = open(path, 0)) < 0) {
        fprintf(2, "find: cannot open %s\n", path);
        return;
    }
    
    if (fstat(fd, &st) < 0) {
        fprintf(2, "find: cannot stat %s\n", path);
        close(fd);
        return;
    }
    
    if (st.type == T_FILE) {
        char *filename = path;
        for (p = path + strlen(path); p >= path && *p != '/'; p--);
        p++;
        filename = p;
        if (strcmp(filename, target_name) == 0) {
            printf("%s\n", path);
            if (cmd_argc > 0) {
                execute_command(path, cmd_args, cmd_argc);
            }
        }
        close(fd);
        return;
    }
    
    if (st.type == T_DIR) {
        strcpy(buf, path);
        p = buf + strlen(buf);
        *p++ = '/';
        while (read(fd, &de, sizeof(de)) == sizeof(de)) {
            if (de.inum == 0 || strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0) {
                continue;
            }
            strcpy(p, de.name);
            find(buf, target_name, cmd_args, cmd_argc);
        }
        close(fd);
        return;
    }
}

int main(int argc, char *argv[]) {
    if (argc < 3) {
        fprintf(2, "Usage: find <directory> <filename> [-exec command [args...]]\n");
        exit(1);
    }
    char **exec_args = 0;
    int exec_argc = 0;
    int i;
    
    // 解析-exec参数
    for (i = 3; i < argc; i++) {
        if (strcmp(argv[i], "-exec") == 0) {
            i++;  // 跳过"-exec"
            exec_args = &argv[i];  // 指向命令名
            exec_argc = argc - i;  // 计算命令参数个数
            break;
        }
    }
    if (exec_argc > 0 && argc - i < 1) {
        fprintf(2, "find: missing command after -exec\n");
        exit(1);
    }
    
    find(argv[1], argv[2], exec_args, exec_argc);
    exit(0);
}