#include "kernel/types.h"
#include "user/user.h"

int main(int argc, char *argv[]) {
    if (argc != 2) {
        write(2, "Usage: sleep <ticks>\n", 21);
        exit(1);
    }
    int sleep_time = atoi(argv[1]);
    pause(sleep_time);
    
    exit(0);
}