/* Expose memory preloaded by QEMU as /dev/shmem/<name>: shmphys <address> <bytes> </name> */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    uint64_t address = strtoull(argv[1], NULL, 0), bytes = strtoull(argv[2], NULL, 0);
    int fd = shm_open(argv[3], O_RDWR | O_CREAT, 0666);
    if (fd == -1 || ThreadCtl(_NTO_TCTL_IO, 0) == -1 ||
        shm_ctl(fd, SHMCTL_PHYS, address, (bytes + 4095) & ~4095ull) == -1) {
        fprintf(stderr, "shmphys %s: %s\n", argv[3], strerror(errno));
        return 1;
    }
    pause(); /* the object lives as long as this process keeps it open */
    return 0;
}
