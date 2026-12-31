/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/*
    Address translation.

    Every bus in the device tree has its own address space. The "ranges" property of a bus maps its
    addresses to those of the parent bus. The "dma-ranges" property does the same for the memory
    addresses that devices on the bus use for DMA.

    Register addresses are translated from the bus of the device up to the root. The memory for DMA
    is translated from the root down to the bus of the device. The addresses at the root are CPU addresses
    (addresses that 68k code can use) if /emu68 has the "guest-ranges" property.
*/

#include <exec/types.h>
#include <common/compiler.h>
#include <proto/devicetree.h>
#include <resources/devicetree.h>

#include "cells.h"

/* The Devicetree Specification's default for a bus without #size-cells */
#define DT_SIZE_CELLS_DEFAULT       1

/* The address space in the first cell of a PCI address. Neither bit is set for configuration space. */
#define DT_PCI_SPACE_IO             0x01000000
#define DT_PCI_SPACE_MEMORY         0x02000000  /* 64-bit memory also has the I/O bit set. It is the same space */

#define DT_ADDRESS_MAX              0xffffffffUL /* the highest CPU address */

/* An address read from a property. */
struct dt_address
{
    uint64_t addr;  /* the address; for PCI without the first cell */
    uint32_t space; /* its address space, see dt_space() */
};

/* A block of addresses that is being translated. */
struct dt_span
{
    struct dt_address start;    /* the first address, in the address space of the current bus */
    uint64_t required;          /* the number of bytes that have to be mapped, or the translation fails */
    uint64_t mapped;            /* the number of bytes that are mapped. Each bus can reduce it */
};

/* One record of "ranges" or "dma-ranges": a block of addresses on both sides of a bus. */
struct dt_record
{
    struct dt_address child;    /* the first address on the bus */
    struct dt_address parent;   /* the first address on the parent bus */
    uint64_t size;              /* the size in bytes */
};

/* A block of memory, and where the devices on a bus see it. */
struct dt_dma
{
    uint64_t cpu;               /* the CPU address of the block */
    struct dt_address bus;      /* the DMA address of the block, on the current bus */
    uint64_t size;              /* the size in bytes */
};

/* One entry of a "reg" property. */
struct dt_reg
{
    struct dt_address start;    /* the first address, in the address space of the parent bus */
    uint64_t size;              /* the size in bytes */
};

/**
 * dt_has_guest_ranges() - Test whether the addresses at the root of the tree are CPU addresses.
 * @DeviceTreeBase: the resource.
 *
 * Return: TRUE if "guest-ranges" in /emu68 is not 0; FALSE if it is 0 or missing.
 */
static BOOL dt_has_guest_ranges(struct DeviceTreeBase *DeviceTreeBase)
{
    return dt_property_value(DeviceTreeBase, DT_OpenKey("/emu68"), "guest-ranges", 0) != 0;
}

/**
 * dt_address_cells() - Get the number of cells in an address on a bus.
 * @DeviceTreeBase: the resource.
 * @bus: the node of the bus.
 *
 * Return: the number of cells.
 */
static uint32_t dt_address_cells(struct DeviceTreeBase *DeviceTreeBase, APTR bus)
{
    return dt_property_value(DeviceTreeBase, bus, "#address-cells", DT_ADDRESS_CELLS_DEFAULT);
}

/**
 * dt_size_cells() - Get the number of cells in a size on a bus.
 * @DeviceTreeBase: the resource.
 * @bus: the node of the bus.
 *
 * Return: the number of cells.
 */
static uint32_t dt_size_cells(struct DeviceTreeBase *DeviceTreeBase, APTR bus)
{
    return dt_property_value(DeviceTreeBase, bus, "#size-cells", DT_SIZE_CELLS_DEFAULT);
}

/**
 * dt_space() - Get the address space of an address.
 * @address: the cells of the address.
 *
 * Only PCI has several address spaces. A PCI address is recognised by its three cells.
 *
 * Return: DT_PCI_SPACE_MEMORY, DT_PCI_SPACE_IO, or 0 for PCI configuration space and all other buses.
 */
static uint32_t dt_space(const struct dt_cells *address)
{
    if (address->count != DT_PCI_ADDRESS_CELLS)
        return 0;

    const uint32_t attributes = address->at[0];
    return (attributes & DT_PCI_SPACE_MEMORY) != 0 ? DT_PCI_SPACE_MEMORY : attributes & DT_PCI_SPACE_IO;
}

/**
 * dt_take_address() - Remove an address from the start of a list of cells.
 * @list: the list. Afterwards it begins with the cell after the address.
 * @cells: the number of cells in the address.
 *
 * Return: the address; address 0 in space 0 if the list is too short.
 */
static struct dt_address dt_take_address(struct dt_cells *list, uint32_t cells)
{
    struct dt_cells address = { .at = NULL, .count = 0 };

    dt_take_cells(list, cells, &address);
    return (struct dt_address){ .addr = dt_number(&address), .space = dt_space(&address) };
}

/**
 * dt_get_reg() - Read one entry of a node's "reg" property.
 * @DeviceTreeBase: the resource.
 * @key: the node.
 * @index: the number of the entry, from 0.
 * @reg: receives the address and the size.
 *
 * Return: TRUE; FALSE if there is no such entry. Then @reg is not changed.
 */
static BOOL dt_get_reg(struct DeviceTreeBase *DeviceTreeBase, APTR key, uint32_t index, struct dt_reg *reg)
{
    const APTR bus = DT_GetParent(key);
    const uint32_t addr_cells = dt_address_cells(DeviceTreeBase, bus);
    const uint32_t size_cells = dt_size_cells(DeviceTreeBase, bus);
    struct dt_cells records = dt_property_cells(DeviceTreeBase, key, "reg");
    struct dt_cells record;

    do
    {
        if (addr_cells == 0 || !dt_take_cells(&records, addr_cells + size_cells, &record))
            return FALSE;
    } while (index-- != 0);

    reg->start = dt_take_address(&record, addr_cells);
    reg->size = dt_number(&record);
    return TRUE;
}

/**
 * dt_take_record() - Remove a record of "ranges" or "dma-ranges" from the start of a list of cells.
 * @DeviceTreeBase: the resource.
 * @bus: the node that has the property.
 * @list: the list. Afterwards it begins with the next record.
 * @record: receives the record.
 *
 * A record has three parts:
 *
 *     child address     address on the bus, #address-cells of the bus
 *     parent address    address on the parent bus, #address-cells of the parent bus
 *     size              #size-cells of the bus
 *
 * Return: TRUE; FALSE if there are no more records. Then @record is not changed.
 */
static BOOL dt_take_record(struct DeviceTreeBase *DeviceTreeBase, APTR bus, struct dt_cells *list,
                           struct dt_record *record)
{
    const uint32_t child_cells = dt_address_cells(DeviceTreeBase, bus);
    const uint32_t parent_cells = dt_address_cells(DeviceTreeBase, DT_GetParent(bus));
    const uint32_t record_cells = child_cells + parent_cells + dt_size_cells(DeviceTreeBase, bus);
    struct dt_cells cells;

    if (record_cells == 0 || !dt_take_cells(list, record_cells, &cells))
        return FALSE;
    record->child = dt_take_address(&cells, child_cells);
    record->parent = dt_take_address(&cells, parent_cells);
    record->size = dt_number(&cells);
    return TRUE;
}

/**
 * dt_cross() - Translate a span from a bus to its parent bus.
 * @DeviceTreeBase: the resource.
 * @bus: the node of the bus.
 * @span: the span. Receives the address on the parent bus and the number of bytes that are mapped.
 *
 * The first record of "ranges" that covers @span->required bytes is used. If the property is empty, the
 * addresses are the same on both sides.
 *
 * Return: TRUE; FALSE if no record covers the span or the bus has no "ranges". Then @span is not changed.
 */
static BOOL dt_cross(struct DeviceTreeBase *DeviceTreeBase, APTR bus, struct dt_span *span)
{
    if (DT_FindProperty(bus, "ranges") == NULL)
        return FALSE;

    struct dt_cells records = dt_property_cells(DeviceTreeBase, bus, "ranges");
    struct dt_record record;

    if (records.count == 0) /* an empty property: the addresses are the same on both sides */
        return TRUE;

    while (dt_take_record(DeviceTreeBase, bus, &records, &record))
    {
        /* Compare distances from the start of the record. The end address would overflow for a record
         * that ends at the top of the 64-bit address space. */
        const uint64_t offset = span->start.addr - record.child.addr;

        if (span->start.space == record.child.space && span->start.addr >= record.child.addr &&
            offset < record.size && span->required <= record.size - offset)
        {
            span->start.addr = record.parent.addr + offset;
            span->start.space = record.parent.space;
            if (span->mapped > record.size - offset)
                span->mapped = record.size - offset;
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * dt_to_68k() - Translate a span from a bus address to a CPU address.
 * @DeviceTreeBase: the resource.
 * @bus: the node of the bus.
 * @span: the span, a bus address. It is modified. Afterwards @span->mapped is the number of bytes that
 *         are mapped by all buses and are below 4 GiB.
 * @address: receives the CPU address.
 *
 * Return: DTERR_OK; DTERR_NOT_MAPPED if a bus on the way to the root does not map the span, or if its
 * end is above 4 GiB. Then @address is not changed.
 */
static LONG dt_to_68k(struct DeviceTreeBase *DeviceTreeBase, APTR bus, struct dt_span *span, APTR *address)
{
    for (APTR parent = DT_GetParent(bus); parent != NULL; bus = parent, parent = DT_GetParent(bus))
    {
        if (!dt_cross(DeviceTreeBase, bus, span))
            return DTERR_NOT_MAPPED;
    }

    if (span->start.addr > DT_ADDRESS_MAX || span->required - 1 > DT_ADDRESS_MAX - span->start.addr)
        return DTERR_NOT_MAPPED;
    if (span->mapped > DT_ADDRESS_MAX - span->start.addr + 1)
        span->mapped = DT_ADDRESS_MAX - span->start.addr + 1;
    *address = (APTR)(uint32_t)span->start.addr;
    return DTERR_OK;
}

/**
 * L_GetRegAddress() - Get the address and size of a device's registers.
 * @key: the node of the device (A0).
 * @index: the number of the entry in "reg", from 0 (D0).
 * @address: receives the CPU address (A1).
 * @size: receives the size in bytes; can be NULL (A2).
 * @DeviceTreeBase: the resource (A6).
 *
 * If the size in "reg" is larger than what the buses map, @size is only the mapped part.
 *
 * Return: DTERR_OK, or another DTERR_ code. Then @address and @size are not changed.
 */
LONG L_GetRegAddress(REGARG(of_node_t *key, "a0"), REGARG(ULONG index, "d0"), REGARG(APTR *address, "a1"),
                     REGARG(ULONG *size, "a2"), REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    struct dt_reg reg;

    if (!dt_has_guest_ranges(DeviceTreeBase))
        return DTERR_NO_GUEST_RANGES;
    if (!dt_get_reg(DeviceTreeBase, key, index, &reg))
        return DTERR_NOT_FOUND;

    /* The device can be used if the first byte is mapped. dt_to_68k() reduces .mapped to the part that
     * all buses map */
    struct dt_span span = { .start = reg.start, .required = 1, .mapped = reg.size };
    const LONG error = dt_to_68k(DeviceTreeBase, DT_GetParent(key), &span, address);

    if (error == DTERR_OK && size != NULL)
        *size = span.mapped > DT_ADDRESS_MAX ? DT_ADDRESS_MAX : (ULONG)span.mapped; /* 4 GiB do not fit */
    return error;
}

/**
 * L_GetBusAddress() - Translate a bus address to a CPU address.
 * @bus: the node of the bus (A0).
 * @addr_high: upper 32 bits of the bus address (D0).
 * @addr_low: lower 32 bits of the bus address. For PCI, an address in memory space (D1).
 * @length: the size of the block in bytes (D2).
 * @address: receives the CPU address (A1).
 * @DeviceTreeBase: the resource (A6).
 *
 * Return: DTERR_OK, or another DTERR_ code. Then @address is not changed. A NULL @bus gives
 * DTERR_NOT_FOUND, a @length of 0 gives DTERR_NOT_MAPPED.
 */
LONG L_GetBusAddress(REGARG(of_node_t *bus, "a0"), REGARG(ULONG addr_high, "d0"), REGARG(ULONG addr_low, "d1"),
                     REGARG(ULONG length, "d2"), REGARG(APTR *address, "a1"),
                     REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    if (!dt_has_guest_ranges(DeviceTreeBase))
        return DTERR_NO_GUEST_RANGES;
    if (bus == NULL) /* needs a test, as DT_GetParent(NULL) returns the root */
        return DTERR_NOT_FOUND;
    if (length == 0)
        return DTERR_NOT_MAPPED;

    struct dt_span span = {
        .start.addr = ((uint64_t)addr_high << 32) | addr_low,
        .start.space = dt_address_cells(DeviceTreeBase, bus) == DT_PCI_ADDRESS_CELLS ? DT_PCI_SPACE_MEMORY : 0,
        .required = length, /* the whole block, or nothing */
        .mapped = length,
    };
    return dt_to_68k(DeviceTreeBase, bus, &span, address);
}

/**
 * dt_dma_translate() - Translate the part of a memory block that a record covers.
 * @block: the block, on the parent bus. Receives the part of it that the record covers, on the bus.
 * @record: a record of the "dma-ranges" of the bus.
 *
 * Return: TRUE; FALSE if the record does not cover any part of the block. Then @block is not changed.
 */
static BOOL dt_dma_translate(struct dt_dma *block, const struct dt_record *record)
{
    /* The part that both cover starts where the later one of the two starts. The other one has bytes
     * before that, which are skipped. */
    const BOOL block_is_later = block->bus.addr >= record->parent.addr;
    const uint64_t skip_in_record = block_is_later ? block->bus.addr - record->parent.addr : 0;
    const uint64_t skip_in_block = block_is_later ? 0 : record->parent.addr - block->bus.addr;

    if (block->bus.space != record->parent.space || skip_in_record >= record->size || skip_in_block >= block->size)
        return FALSE;

    const uint64_t left_in_record = record->size - skip_in_record;

    block->cpu += skip_in_block;
    block->size -= skip_in_block;
    if (block->size > left_in_record)
        block->size = left_in_record;
    block->bus.addr = record->child.addr + skip_in_record;
    block->bus.space = record->child.space;
    return TRUE;
}

/**
 * dt_get_dma() - Get a memory block that the devices on a bus can access by DMA.
 * @DeviceTreeBase: the resource.
 * @bus: the node of the bus.
 * @index: the number of the block, from 0.
 * @block: receives the block.
 *
 * At the root there is one block, the whole address space of the CPU. Each bus on the way down to
 * @bus translates the blocks of its parent. With several records in its "dma-ranges", one block can
 * become several.
 *
 * The function calls itself for the parent bus. The depth is that of the bus in the tree, at most four
 * in the trees of the Pi.
 *
 * Return: TRUE; FALSE if there is no such block. Then the content of @block is undefined.
 */
static BOOL dt_get_dma(struct DeviceTreeBase *DeviceTreeBase, APTR bus, ULONG index, struct dt_dma *block)
{
    APTR parent = DT_GetParent(bus);

    if (parent == NULL) /* this is the root */
    {
        *block = (struct dt_dma){ .size = DT_ADDRESS_MAX };
        return index == 0;
    }
    if (DT_FindProperty(bus, "dma-ranges") == NULL)
        return FALSE;

    const struct dt_cells records = dt_property_cells(DeviceTreeBase, bus, "dma-ranges");
    if (records.count == 0) /* an empty property: the addresses are the same on both sides */
        return dt_get_dma(DeviceTreeBase, parent, index, block);

    /* Each record that covers a part of one of the parent bus's blocks gives a block of this bus */
    for (ULONG i = 0;; i++)
    {
        struct dt_cells list = records;
        struct dt_record record;
        struct dt_dma above;

        if (!dt_get_dma(DeviceTreeBase, parent, i, &above))
            return FALSE; /* the parent bus has no more blocks */

        while (dt_take_record(DeviceTreeBase, bus, &list, &record))
        {
            *block = above;
            if (dt_dma_translate(block, &record) && index-- == 0)
                return TRUE;
        }
    }
}

/**
 * L_GetDMARange() - Get a memory range that a device can access by DMA.
 * @key: the node of the device (A0).
 * @index: the number of the range, from 0 (D0).
 * @range: receives the range, and the offset between CPU and DMA addresses (A1).
 * @DeviceTreeBase: the resource (A6).
 *
 * Return: DTERR_OK; DTERR_NO_GUEST_RANGES; DTERR_NOT_FOUND if there is no such range. On an error @range
 * is not changed.
 */
LONG L_GetDMARange(REGARG(of_node_t *key, "a0"), REGARG(ULONG index, "d0"), REGARG(struct DTDMARange *range, "a1"),
                   REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    if (!dt_has_guest_ranges(DeviceTreeBase))
        return DTERR_NO_GUEST_RANGES;

    /* Find the first bus above the device that has "dma-ranges". The ones below it are skipped,
     * for example a PCI bridge behind the host bridge. All buses above it need the property. */
    APTR bus = key != NULL ? DT_GetParent(key) : NULL;
    while (bus != NULL && DT_FindProperty(bus, "dma-ranges") == NULL)
        bus = DT_GetParent(bus);

    struct dt_dma block;
    if (bus == NULL || !dt_get_dma(DeviceTreeBase, bus, index, &block))
        return DTERR_NOT_FOUND;

    const uint64_t offset = block.bus.addr - block.cpu;
    range->start = (ULONG)block.cpu;
    range->end = (ULONG)(block.cpu + block.size);
    range->offsetHigh = (ULONG)(offset >> 32);
    range->offsetLow = (ULONG)offset;
    return DTERR_OK;
}

/**
 * dt_has_bits() - Test whether a DMA address has at most a number of bits.
 * @address: the address.
 * @bits: the number of bits.
 *
 * The two halves are compared, as a 64-bit shift by a variable needs a function of libgcc, which is not
 * linked.
 *
 * Return: TRUE if all higher bits are 0.
 */
static BOOL dt_has_bits(uint64_t address, ULONG bits)
{
    const uint32_t high = (uint32_t)(address >> 32);
    const uint32_t low = (uint32_t)address;

    if (bits >= 64)
        return TRUE;
    if (bits >= 32)
        return high >> (bits - 32) == 0;
    return high == 0 && low >> bits == 0;
}

/**
 * dt_dma_range_fits() - Test whether a range contains a memory block and the device can use its addresses.
 * @range: the range.
 * @address: the CPU address of the block.
 * @length: the size of the block in bytes.
 * @address_bits: the width of the DMA addresses that the device supports.
 *
 * Return: TRUE if the whole block is in the range and all DMA addresses of the range have at most
 * @address_bits bits.
 */
static BOOL dt_dma_range_fits(const struct DTDMARange *range, ULONG address, ULONG length, ULONG address_bits)
{
    const uint64_t offset = DTDMA_OFFSET(range);

    if (address < range->start || address >= range->end || length > range->end - address)
        return FALSE;

    return dt_has_bits(range->start + offset, address_bits) && dt_has_bits(range->end - 1 + offset, address_bits);
}

/**
 * L_FindDMARange() - Find the DMA range that contains a memory block.
 * @key: the node of the device (A0).
 * @address: the CPU address of the block (A1).
 * @length: the size of the block in bytes (D0).
 * @address_bits: the width of the DMA addresses that the device supports, for example 32 (D1).
 * @range: receives the range, as DT_GetDMARange() returns it (A2).
 * @DeviceTreeBase: the resource (A6).
 *
 * Return: DTERR_OK; DTERR_NO_GUEST_RANGES; DTERR_NOT_FOUND if there is no such range. On an error @range is
 * not changed.
 */
LONG L_FindDMARange(REGARG(of_node_t *key, "a0"), REGARG(APTR address, "a1"), REGARG(ULONG length, "d0"),
                    REGARG(ULONG address_bits, "d1"), REGARG(struct DTDMARange *range, "a2"),
                    REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    struct DTDMARange candidate;
    LONG error;

    for (ULONG index = 0; (error = DT_GetDMARange(key, index, &candidate)) == DTERR_OK; index++)
    {
        if (dt_dma_range_fits(&candidate, (ULONG)address, length, address_bits))
        {
            *range = candidate;
            return DTERR_OK;
        }
    }
    return error;
}
