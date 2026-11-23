#pragma once
#include_next <sys/mman.h>
#include <stdint.h>
#define PROT_NOCACHE 0x0800
void *mmap_device_memory(void *addr, size_t len, int prot, int flags, uint64_t physical);
int   munmap_device_memory(void *addr, size_t len);
