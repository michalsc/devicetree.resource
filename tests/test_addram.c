/* SPDX-License-Identifier: MPL-2.0 */
// Compile the original resource's RAM-registration source against API spies.
// Numeric guest addresses are recorded, never dereferenced on the host.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t ULONG;
typedef void* APTR;
struct ExecBase { int unused; };
struct Library { int unused; };
struct ConfigDev { APTR cd_BoardAddr; ULONG cd_BoardSize; };
#define MEMF_FAST 1
#define MEMF_LOCAL 2
#define MEMF_KICK 4
#define MEMF_PUBLIC 8
#define __DEVICETREE_H
#define bug(...) ((void)0)

static ULONG cells = 2, memory[4];
static struct ConfigDev boards[4];
static unsigned board_count, added_count;
static uint64_t added_base, added_size;
static uint64_t first_base, first_size;
static APTR DT_OpenKey(const char* name) { return (APTR)name; }
static APTR DT_FindProperty(APTR key, const char* name)
{
    (void)key;
    return !strcmp(name, "reg") ? memory : &cells;
}
static APTR DT_GetPropValue(APTR property) { return property; }
static ULONG DT_GetPropLen(APTR property) { assert(property == memory); return sizeof(memory); }
static struct Library* OpenLibrary(const char* name, ULONG version)
{
    assert(!strcmp(name, "expansion.library") && !version);
    return (APTR)(uintptr_t)0x1000;
}
static void CloseLibrary(struct Library* library) { assert(library == (APTR)(uintptr_t)0x1000); }
static struct ConfigDev* FindConfigDev(struct ConfigDev* previous, int maker, int product)
{
    assert(maker == -1 && product == -1);
    unsigned index = previous ? (unsigned)(previous - boards) + 1 : 0;
    return index < board_count ? &boards[index] : NULL;
}
static ULONG TypeOfMem(APTR address)
{
    assert((uintptr_t)address < UINT32_C(0x80000000));
    return 0;
}
static void AddMemList(ULONG size, ULONG flags, int priority, APTR address, const char* name)
{
    assert(flags == (MEMF_FAST | MEMF_LOCAL | MEMF_KICK | MEMF_PUBLIC));
    assert(priority == 40 && !strcmp(name, "expansion memory"));
    ++added_count;
    added_base = (uintptr_t)address;
    added_size = size;
    if (added_count == 1) { first_base = added_base; first_size = added_size; }
    assert(size && added_base + added_size <= UINT32_C(0x80000000));
}

#include "addram.c"

static void check(ULONG base, ULONG size, uint64_t expected_base, uint64_t expected_size)
{
    memory[0] = 0; memory[1] = base; memory[2] = 0; memory[3] = size;
    added_count = 0;
    Add_DT_Memory(NULL, NULL);
    assert(added_count == (expected_size != 0));
    if (expected_size) { assert(added_base == expected_base && added_size == expected_size); }
}

int main(void)
{
    // The production PC ROM board is disjoint from all Amiga-usable RAM.
    boards[0] = (struct ConfigDev){(APTR)(uintptr_t)0xf2800000, 0x800000};
    board_count = 1;
    check(0x40000000, 0x10000000, 0x40000000, 0x10000000);
    check(0x40000000, 0x50000000, 0x40000000, 0x40000000);
    // A disjoint board below 2 GiB must not discard or grow this bank either.
    boards[0] = (struct ConfigDev){(APTR)(uintptr_t)0x60000000, 0x1000000};
    check(0x40000000, 0x10000000, 0x40000000, 0x10000000);
    check(0x50000000, 0x10000000, 0x50000000, 0x10000000);
    check(0x61000000, 0x10000000, 0x61000000, 0x10000000);
    // Retain the original policy of advancing past overlapping Zorro space.
    check(0x60000000, 0x2000000, 0x61000000, 0x1000000);
    check(0x60800000, 0x1000000, 0x61000000, 0x800000);
    check(0x60800000, 0x100000, 0, 0);
    // Widen board-end arithmetic; a board ending at 4 GiB cannot wrap to zero.
    boards[0] = (struct ConfigDev){(APTR)(uintptr_t)0x70000000, 0x90000000};
    check(0x78000000, 0x10000000, 0, 0);
    check(0x80000000, 0x10000000, 0, 0);
    // A single bank spanning the Z3 boundary must be treated like two banks.
    boards[0] = (struct ConfigDev){(APTR)(uintptr_t)0x40000000, 0x800000};
    memory[0] = 0; memory[1] = 0x1000000; memory[2] = 0; memory[3] = 0x7e000000;
    added_count = 0;
    Add_DT_Memory(NULL, NULL);
    assert(added_count == 2);
    assert(first_base == 0x1000000 && first_size == 0x3f000000);
    assert(added_base == 0x40800000 && added_size == 0x3e800000);
    board_count = 0;
    check(0x40000000, 0x10000000, 0x40000000, 0x10000000);
    check(0x1000000, 0x1e000000, 0x1000000, 0x1e000000);
    puts("PASS: original devicetree.resource RAM registration respects board overlap and the 2 GiB limit");
}
