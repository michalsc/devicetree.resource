/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/*
    Finding the interrupt controller of a device.

    An interrupt is identified by its "interrupt parent" and an "interrupt specifier". The specifier
    is an array of cells whose length and format are defined by the interrupt parent. The parent is
    one of:

    - An interrupt controller.
    - An interrupt nexus. This is a node, usually a bus, with an "interrupt-map" property. The
      property maps each interrupt of the nexus to an interrupt of another interrupt parent. A PCI
      host bridge is a nexus. Its interrupts are the pins INTA to INTD.

    The functions below follow the maps until they reach an interrupt controller.
*/

#include <exec/types.h>
#include <common/compiler.h>
#include <proto/devicetree.h>
#include <resources/devicetree.h>

#include "cells.h"

/* Give up after this many maps, in case the tree contains a loop. The Pi's trees need only one map. */
#define DT_INTERRUPT_MAPS_MAX   8

#define DT_PCI_PIN_FIRST        1   /* INTA */
#define DT_PCI_PIN_LAST         4   /* INTD */
#define DT_PCI_INTERRUPT_CELLS  1   /* the specifier is just the pin number */
#define DT_PCI_DEVFN_MAX        255 /* device 31, function 7 */
#define DT_PCI_DEVFN_SHIFT      8   /* position of the device and function number in the first cell of a PCI address */
#define DT_PCI_BUS_SHIFT        16  /* position of the bus number there */

/**
 * dt_take_interrupt() - Remove an interrupt specifier from the start of a list of cells.
 * @DeviceTreeBase: the resource.
 * @parent: the interrupt parent. Its #interrupt-cells gives the length of the specifier.
 * @list: the list. Afterwards it begins with the cell after the specifier.
 * @interrupt: receives @parent and the specifier.
 *
 * Return: TRUE; FALSE if @parent has no #interrupt-cells or the list is too short. Then @interrupt is not
 * changed.
 */
static BOOL dt_take_interrupt(struct DeviceTreeBase *DeviceTreeBase, APTR parent, struct dt_cells *list,
                              struct DTInterrupt *interrupt)
{
    const uint32_t cells = dt_property_value(DeviceTreeBase, parent, "#interrupt-cells", 0);
    struct dt_cells specifier;

    if (cells == 0 || !dt_take_cells(list, cells, &specifier))
        return FALSE;
    *interrupt = (struct DTInterrupt){
        .controller = parent, .specifier = (const ULONG *)specifier.at, .cells = cells
    };
    return TRUE;
}

/**
 * dt_interrupt_parent() - Find the interrupt parent of a node.
 * @DeviceTreeBase: the resource.
 * @key: the node.
 *
 * If the node has "interrupt-parent", that property refers to it. If not, it is the closest node above
 * that has #interrupt-cells. An "interrupt-parent" found on the way up counts too.
 *
 * Return: the interrupt parent; NULL if there is none.
 */
static APTR dt_interrupt_parent(struct DeviceTreeBase *DeviceTreeBase, APTR key)
{
    while (key != NULL)
    {
        struct dt_cells named = dt_property_cells(DeviceTreeBase, key, "interrupt-parent");
        struct DTReference parent;

        if (dt_take_reference(DeviceTreeBase, &named, NULL, &parent))
            return parent.key;

        key = DT_GetParent(key);
        if (DT_FindProperty(key, "#interrupt-cells") != NULL)
            return key;
    }
    return NULL;
}

/**
 * dt_get_interrupt() - Read an interrupt from a node's properties.
 * @DeviceTreeBase: the resource.
 * @key: the node.
 * @index: the number of the interrupt, from 0.
 * @interrupt: receives the interrupt parent and the specifier. The parent can be a nexus.
 *
 * The interrupts are in one of two properties:
 *
 *     interrupts             a list of specifiers. All have the same interrupt parent
 *     interrupts-extended    a list of phandles, each followed by a specifier for that parent
 *
 * If a node has both, "interrupts-extended" is used.
 *
 * Return: TRUE; FALSE if there is no such interrupt. Then the content of @interrupt is undefined.
 */
static BOOL dt_get_interrupt(struct DeviceTreeBase *DeviceTreeBase, APTR key, uint32_t index,
                             struct DTInterrupt *interrupt)
{
    if (DT_FindProperty(key, "interrupts-extended") != NULL)
    {
        struct DTReference reference;

        if (DT_GetReference(key, "interrupts-extended", "#interrupt-cells", index, &reference) != DTERR_OK)
            return FALSE;
        *interrupt = (struct DTInterrupt){
            .controller = reference.key, .specifier = reference.args, .cells = reference.cells
        };
        return interrupt->cells != 0;
    }

    struct dt_cells list = dt_property_cells(DeviceTreeBase, key, "interrupts");
    APTR parent = dt_interrupt_parent(DeviceTreeBase, key);

    do
    {
        if (!dt_take_interrupt(DeviceTreeBase, parent, &list, interrupt))
            return FALSE;
    } while (index-- != 0);
    return TRUE;
}

/**
 * dt_unit_address() - Get the address of a device on its bus, as cells.
 * @DeviceTreeBase: the resource.
 * @key: the node of the device.
 *
 * This is the address in the first entry of "reg".
 *
 * Return: the cells; an empty list if the node has no "reg".
 */
static struct dt_cells dt_unit_address(struct DeviceTreeBase *DeviceTreeBase, APTR key)
{
    struct dt_cells reg = dt_property_cells(DeviceTreeBase, key, "reg");
    const uint32_t cells = dt_property_value(DeviceTreeBase, DT_GetParent(key), "#address-cells",
                                             DT_ADDRESS_CELLS_DEFAULT);

    if (reg.count > cells)
        reg.count = cells;
    return reg;
}

/**
 * dt_map_matches() - Test whether an entry of an "interrupt-map" is the one for an interrupt.
 * @child: the first part of the entry: the address of a device and an interrupt specifier.
 * @mask: the "interrupt-map-mask" of the nexus.
 * @address: the address of the device that has the interrupt.
 * @interrupt: the interrupt.
 *
 * @child is compared with @address followed by the specifier of @interrupt. Only the bits that are set in
 * @mask are compared.
 *
 * The PCIe bridges of the Pi have the mask <0 0 0 7>. The first three cells are the address, so the
 * address is ignored. The last cell is the interrupt pin, and its lowest three bits are compared.
 *
 * Return: TRUE if the entry matches.
 */
static BOOL dt_map_matches(const struct dt_cells *child, const struct dt_cells *mask, const struct dt_cells *address,
                           const struct DTInterrupt *interrupt)
{
    /* The entry consists of the address and the specifier. The length of the specifier is known */
    const uint32_t address_cells = child->count - interrupt->cells;

    for (uint32_t i = 0; i < child->count; i++)
    {
        /* If the device has no address, use 0 */
        const uint32_t wanted = i < address_cells ? dt_cell(address, i, 0) : interrupt->specifier[i - address_cells];
        const uint32_t differing = wanted ^ child->at[i];       /* the bits that differ */
        const uint32_t compared = dt_cell(mask, i, 0xffffffff); /* the bits to compare: all if there is no mask */

        if ((differing & compared) != 0)
            return FALSE;
    }
    return TRUE;
}

/**
 * dt_map_interrupt() - Translate an interrupt with the "interrupt-map" of a nexus.
 * @DeviceTreeBase: the resource.
 * @interrupt: an interrupt of the nexus. Receives the next interrupt parent and the specifier there.
 * @address: the address of the device that has the interrupt. Receives the address at the next parent.
 *
 * Each entry of the map assigns an interrupt of the nexus ("here") to an interrupt of another parent
 * ("there"). For example, the PCIe bridge of a CM4 has the interrupts INTA to INTD (1 to 4), and they all go
 * to the GIC:
 *
 *     here                       there
 *     address   specifier        node    address   specifier
 *     0 0 0     1                &gic    -         0 143 4
 *     0 0 0     2                &gic    -         0 144 4
 *     0 0 0     3                &gic    -         0 145 4
 *     0 0 0     4                &gic    -         0 146 4
 *
 * If a PCI device uses INTB, @interrupt has the specifier 2. The second entry matches, so @interrupt
 * becomes the specifier <0 144 4> of the GIC.
 *
 * In the tree, the table is one long list of cells. The number of cells in each part comes from:
 *
 *     here: address, specifier     #address-cells and #interrupt-cells of the nexus (here 3 and 1)
 *     node                         always one cell, a phandle
 *     there: address, specifier    #address-cells and #interrupt-cells of that node (here none and 3)
 *
 * The entries can therefore have different lengths and have to be read from the beginning.
 *
 * The next parent can be another nexus. The caller then calls this function again.
 *
 * Return: TRUE; FALSE if no entry matches or the table is damaged. Then nothing is changed.
 */
static BOOL dt_map_interrupt(struct DeviceTreeBase *DeviceTreeBase, struct DTInterrupt *interrupt,
                             struct dt_cells *address)
{
    const APTR nexus = interrupt->controller;
    const uint32_t child_cells = dt_property_value(DeviceTreeBase, nexus, "#address-cells", 0) + interrupt->cells;
    const struct dt_cells mask = dt_property_cells(DeviceTreeBase, nexus, "interrupt-map-mask");
    struct dt_cells map = dt_property_cells(DeviceTreeBase, nexus, "interrupt-map"); /* the part not read yet */
    struct dt_cells child; /* the "here" part of an entry */

    /* Read one entry per iteration */
    while (dt_take_cells(&map, child_cells, &child))
    {
        /* The "there" part. The node comes first, its properties give the length of the rest */
        struct DTReference parent;
        struct dt_cells parent_address;
        struct DTInterrupt wired;

        if (!dt_take_reference(DeviceTreeBase, &map, NULL, &parent))
            return FALSE;

        const uint32_t parent_cells = dt_property_value(DeviceTreeBase, parent.key, "#address-cells", 0);

        /* Read the whole entry before comparing it, so that the next iteration starts at the next
         * entry. If the node does not exist, the length is unknown and the rest of the map cannot be read. */
        if (!dt_take_cells(&map, parent_cells, &parent_address) ||
            !dt_take_interrupt(DeviceTreeBase, parent.key, &map, &wired))
            return FALSE;

        /* If "here" matches the interrupt, "there" is the result */
        if (dt_map_matches(&child, &mask, address, interrupt))
        {
            *interrupt = wired;
            *address = parent_address;
            return TRUE;
        }
    }
    return FALSE;
}

/**
 * dt_to_controller() - Follow an interrupt until it arrives at an interrupt controller.
 * @DeviceTreeBase: the resource.
 * @interrupt: the interrupt. Receives the controller and the specifier there.
 * @address: the address of the device that has the interrupt. It is changed.
 *
 * Return: TRUE; FALSE if the interrupt does not arrive at a controller. Then the content of @interrupt is
 * undefined.
 */
static BOOL dt_to_controller(struct DeviceTreeBase *DeviceTreeBase, struct DTInterrupt *interrupt,
                             struct dt_cells *address)
{
    for (uint32_t maps = 0; maps <= DT_INTERRUPT_MAPS_MAX; maps++)
    {
        if (DT_FindProperty(interrupt->controller, "interrupt-controller") != NULL)
            return TRUE;
        if (!dt_map_interrupt(DeviceTreeBase, interrupt, address))
            return FALSE;
    }
    return FALSE;
}

/**
 * L_GetInterrupt() - Get an interrupt of a device.
 * @key: the node of the device (A0).
 * @index: the number of the interrupt, from 0 (D0).
 * @interrupt: receives the interrupt controller and the specifier (A1).
 * @DeviceTreeBase: the resource (A6).
 *
 * An interrupt controller can itself be connected to another controller. The result is the one closest to
 * the device.
 *
 * Return: DTERR_OK; DTERR_NOT_FOUND if the node has no such interrupt; DTERR_NOT_MAPPED if the interrupt
 * does not arrive at a controller. On an error @interrupt is not changed.
 */
LONG L_GetInterrupt(REGARG(of_node_t *key, "a0"), REGARG(ULONG index, "d0"),
                    REGARG(struct DTInterrupt *interrupt, "a1"),
                    REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    struct DTInterrupt found;
    struct dt_cells address = dt_unit_address(DeviceTreeBase, key);

    if (!dt_get_interrupt(DeviceTreeBase, key, index, &found))
        return DTERR_NOT_FOUND;
    if (!dt_to_controller(DeviceTreeBase, &found, &address))
        return DTERR_NOT_MAPPED;
    *interrupt = found;
    return DTERR_OK;
}

/**
 * L_GetPCIInterrupt() - Get the interrupt of a PCI device.
 * @bridge: the node of the PCI host bridge (A0).
 * @devfn: the device's number on the root bus, device << 3 | function (D0).
 * @pin: the interrupt pin, 1 = INTA to 4 = INTD (D1).
 * @interrupt: receives the interrupt controller and the specifier (A1).
 * @DeviceTreeBase: the resource (A6).
 *
 * For a device behind PCI-to-PCI bridges, @devfn is the bridge on the root bus and @pin is the pin on which
 * the interrupt arrives there. The caller has to calculate this pin, see Autodocs/devicetree.doc.
 *
 * Return: DTERR_OK; DTERR_NOT_FOUND if @bridge is not a PCI host bridge, @devfn is above 255 or @pin is not 1 to 4;
 * DTERR_NOT_MAPPED if the bridge has no entry for the pin or the interrupt does not arrive at a
 * controller. On an error @interrupt is not changed.
 */
LONG L_GetPCIInterrupt(REGARG(of_node_t *bridge, "a0"), REGARG(ULONG devfn, "d0"), REGARG(ULONG pin, "d1"),
                       REGARG(struct DTInterrupt *interrupt, "a1"),
                       REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    /* PCI devices have no node. These are the values its "reg" and "interrupts" would have. The first cell
     * of "bus-range" is the number of the root bus. Without the property it is 0 */
    const uint32_t root_bus = dt_property_value(DeviceTreeBase, bridge, "bus-range", 0);
    const uint32_t unit_address[DT_PCI_ADDRESS_CELLS] = {
        (root_bus << DT_PCI_BUS_SHIFT) | (devfn << DT_PCI_DEVFN_SHIFT), 0, 0
    };
    const ULONG specifier[DT_PCI_INTERRUPT_CELLS] = { pin };
    struct dt_cells address = { .at = unit_address, .count = DT_PCI_ADDRESS_CELLS };
    struct DTInterrupt found = { .controller = bridge, .specifier = specifier, .cells = DT_PCI_INTERRUPT_CELLS };

    if (devfn > DT_PCI_DEVFN_MAX || pin < DT_PCI_PIN_FIRST || pin > DT_PCI_PIN_LAST ||
        dt_property_value(DeviceTreeBase, bridge, "#address-cells", 0) != DT_PCI_ADDRESS_CELLS ||
        dt_property_value(DeviceTreeBase, bridge, "#interrupt-cells", 0) != DT_PCI_INTERRUPT_CELLS)
        return DTERR_NOT_FOUND;

    /* Always apply the map of the bridge first. This replaces the specifier above, which is on the stack
     * and must not be returned, with one in the tree. */
    if (!dt_map_interrupt(DeviceTreeBase, &found, &address) || !dt_to_controller(DeviceTreeBase, &found, &address))
        return DTERR_NOT_MAPPED;
    *interrupt = found;
    return DTERR_OK;
}
