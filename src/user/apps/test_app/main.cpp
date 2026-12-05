#include <cpos/api.hpp>
#include <cpos/syscall.hpp>

int main() {
    cpos::print("Hello from ComputiOS Ring 3!\n");

    const char* path = "1:/etc/user_test.txt";
    const char* msg  = "Written from Ring 3 via CPFS WAL!\n";

    int64_t fd = cpos::sys::open(path, cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
    if (fd >= 0) {
        cpos::sys::write(fd, msg, cpos::strlen(msg));
        cpos::sys::close(fd);
    } else {
        cpos::print("Ring 3: open for write failed!\n");
        return 1;
    }

    fd = cpos::sys::open(path, cpos::sys::O_READ);
    if (fd >= 0) {
        char buf[64] = {};
        int64_t n = cpos::sys::read(fd, buf, sizeof(buf) - 1);
        cpos::sys::close(fd);
        if (n > 0) {
            cpos::print("Ring 3 readback: ");
            cpos::print(buf);
        }
    } else {
        cpos::print("Ring 3: open for read failed!\n");
        return 1;
    }

    return 0;
}