#ifndef __CELLS_H
#define __CELLS_H

/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#include "devicetree.h"

/* The Devicetree Specification's default for a bus without #address-cells */
#define DT_ADDRESS_CELLS_DEFAULT    2

/* A PCI address has three cells. The first contains the address space (configuration, I/O
 * or memory), the other two are the address in that space. */
#define DT_PCI_ADDRESS_CELLS        3

/* The tree stores numbers as 32-bit "cells". This is a list of cells: a whole property or a
 * part of one. */
struct dt_cells
{
    const uint32_t *at; /* the first cell */
    uint32_t count;     /* the number of cells */
};

uint64_t dt_number(const struct dt_cells *cells);
struct dt_cells dt_property_cells(struct DeviceTreeBase *DeviceTreeBase, APTR key, CONST_STRPTR propname);
uint32_t dt_cell(const struct dt_cells *cells, uint32_t index, uint32_t def_val);
uint32_t dt_property_value(struct DeviceTreeBase *DeviceTreeBase, APTR key, CONST_STRPTR propname, uint32_t def_val);
BOOL dt_take_cells(struct dt_cells *list, uint32_t count, struct dt_cells *taken);
BOOL dt_take_reference(struct DeviceTreeBase *DeviceTreeBase, struct dt_cells *list, CONST_STRPTR cells_name,
                       struct DTReference *reference);

#endif /* __CELLS_H */
