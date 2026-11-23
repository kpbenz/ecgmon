#pragma once
#include <stddef.h>
#include <errno.h>
#ifndef EOK
#define EOK 0
#endif
int devctl(int fd, int dcmd, void *dev_data_ptr, size_t n_bytes, int *dev_info_ptr);
