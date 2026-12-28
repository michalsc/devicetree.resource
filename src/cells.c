/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#include <exec/types.h>
#include <common/compiler.h>
#include <proto/devicetree.h>

#include "cells.h"

/**
 * dt_number() - Combine cells into one number.
 * @cells: the cells, the most significant one first.
 *
 * The result has 64 bits. If there are more than two cells, only the last two are used.
 *
 * Return: the number; 0 if the list is empty.
 */
uint64_t dt_number(const struct dt_cells *cells)
{
    uint64_t value = 0;

    for (uint32_t i = 0; i < cells->count; i++)
    {
        value = (value << 32) | cells->at[i];
    }
    return value;
}

/**
 * dt_property_cells() - Get a property as a list of cells.
 * @DeviceTreeBase: the resource.
 * @key: the node.
 * @propname: the property's name.
 *
 * Return: the cells; an empty list if the node does not have the property.
 */
struct dt_cells dt_property_cells(struct DeviceTreeBase *DeviceTreeBase, APTR key, CONST_STRPTR propname)
{
    APTR property = DT_FindProperty(key, propname);

    return (struct dt_cells){ .at = DT_GetPropValue(property), .count = DT_GetPropLen(property) / sizeof(uint32_t) };
}

/**
 * dt_cell() - Read one cell of a list.
 * @cells: the list.
 * @index: the number of the cell, from 0.
 * @def_val: the value to return if the list has no such cell.
 *
 * Return: the cell, or @def_val.
 */
uint32_t dt_cell(const struct dt_cells *cells, uint32_t index, uint32_t def_val)
{
    return index < cells->count ? cells->at[index] : def_val;
}

/**
 * dt_property_value() - Read a property that consists of one number.
 * @DeviceTreeBase: the resource.
 * @key: the node.
 * @propname: the property's name.
 * @def_val: the value to return if the property is missing or empty.
 *
 * Return: the property's first cell, or @def_val.
 */
uint32_t dt_property_value(struct DeviceTreeBase *DeviceTreeBase, APTR key, CONST_STRPTR propname, uint32_t def_val)
{
    const struct dt_cells value = dt_property_cells(DeviceTreeBase, key, propname);

    return dt_cell(&value, 0, def_val);
}

/**
 * dt_take_cells() - Remove cells from the start of a list.
 * @list: the list. Afterwards it begins with the first cell that was not removed.
 * @count: the number of cells to remove.
 * @taken: receives the removed cells.
 *
 * Return: TRUE; FALSE if the list has fewer than @count cells. Then nothing is changed.
 */
BOOL dt_take_cells(struct dt_cells *list, uint32_t count, struct dt_cells *taken)
{
    if (count > list->count)
        return FALSE;
    *taken = (struct dt_cells){ .at = list->at, .count = count };
    list->at += count;
    list->count -= count;
    return TRUE;
}
