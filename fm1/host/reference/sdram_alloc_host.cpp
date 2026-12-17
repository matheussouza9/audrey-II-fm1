// Host stand-in for Source/memory/sdram_alloc.cpp: plain aligned heap memory.
#include "memory/sdram_alloc.h"
#include <cstdlib>

void* infrasonic::SDRAM::allocate_raw(size_t size, size_t alignment)
{
    if (alignment < sizeof(void*)) alignment = sizeof(void*);
    size = (size + alignment - 1) / alignment * alignment;
    return std::aligned_alloc(alignment, size);
}
