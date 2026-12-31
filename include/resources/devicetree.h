#ifndef RESOURCES_DEVICETREE_H
#define RESOURCES_DEVICETREE_H

/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/*
    devicetree.resource, structures and error codes of the version 2 functions

    The functions are described in Autodocs/devicetree.doc. Check the version before calling them,
    OpenResource() does not:

        DeviceTreeBase = OpenResource("devicetree.resource");
        if (DeviceTreeBase != NULL && ((struct Library *)DeviceTreeBase)->lib_Version >= 2)

    A key is a device tree node. A CPU address is an address that 68k code can use as a pointer.
*/

#ifndef EXEC_TYPES_H
#include <exec/types.h>
#endif

#define DTERR_OK                0   /* success */
#define DTERR_NO_GUEST_RANGES   1   /* not supported by this version of Emu68: "guest-ranges" in /emu68 is
                                       missing or 0, so the tree does not contain CPU addresses. Returned by
                                       DT_GetRegAddress(), DT_GetBusAddress(), DT_GetDMARange() and
                                       DT_FindDMARange() */
#define DTERR_NOT_FOUND         2   /* the node, "reg" entry, DMA range, interrupt or reference does not
                                       exist */
#define DTERR_NOT_MAPPED        3   /* the address or interrupt cannot be translated, or the address does
                                       not fit in 32 bits */

/*
    A memory range that a device can access by DMA.

    A buffer is inside the range if:

        address >= start && address < end && length <= end - address

    The DMA address of the buffer is the 64-bit sum of its CPU address and the offset. The offset
    may be negative (two's complement), so ignore the carry. DT_FindDMARange() only returns a range
    whose DMA addresses the device supports. With DT_GetDMARange() the driver has to check that.
*/
struct DTDMARange
{
    ULONG start;        /* CPU address of the start of the range */
    ULONG end;          /* CPU address of the end of the range, exclusive. 0xffffffff if it ends at 4 GiB */
    ULONG offsetHigh;   /* DMA address - CPU address, upper 32 bits */
    ULONG offsetLow;    /* DMA address - CPU address, lower 32 bits */
};

/* The offset as one 64-bit number. range is a pointer to a struct DTDMARange */
#define DTDMA_OFFSET(range) (((unsigned long long)(range)->offsetHigh << 32) | (range)->offsetLow)

/*
    An interrupt.

    The specifier identifies the interrupt at its controller. The format depends on the type of
    controller. The GIC uses three cells: type, number and trigger flags.
*/
struct DTInterrupt
{
    APTR controller;            /* the node of the interrupt controller */
    const ULONG *specifier;     /* the interrupt specifier, an array in the device tree. Read-only */
    ULONG cells;                /* number of elements in specifier */
};

/*
    A reference to another node, with arguments for it.

    The meaning of the arguments depends on the type of the other node. For a GPIO controller of the
    Pi they are the number of the pin and its flags.
*/
struct DTReference
{
    APTR key;                   /* the other node */
    const ULONG *args;          /* the arguments, an array in the device tree. Read-only. NULL without
                                   cellsName */
    ULONG cells;                /* number of elements in args */
};

#endif /* RESOURCES_DEVICETREE_H */
