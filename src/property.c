/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/*
    Reading properties of common formats: a number, a list of references to other nodes, and the reserved
    pins of a GPIO controller.
*/

#include <exec/types.h>
#include <common/compiler.h>
#include <proto/devicetree.h>
#include <resources/devicetree.h>

#include "cells.h"

#define DT_PHANDLE_NONE         0   /* marks an empty entry in a list of references */
#define DT_PIN_RANGE_CELLS      2   /* an entry of "gpio-reserved-ranges": the first pin and the number of pins */

/**
 * dt_take_reference() - Remove a reference to a node from the start of a list of cells.
 * @DeviceTreeBase: the resource.
 * @list: the list. Afterwards it begins with the cell after the reference.
 * @cells_name: the property of the other node that contains the number of arguments, for example
 *              "#gpio-cells"; NULL if no arguments follow the phandle.
 * @reference: receives the node and the arguments. The node is NULL if the entry is empty (phandle 0), or if
 *             @cells_name is NULL and no node has the phandle.
 *
 * An empty entry consists of the phandle alone.
 *
 * Return: TRUE; FALSE if the list is empty or too short, or if the number of arguments is unknown because
 * the node or its property @cells_name does not exist. Then the end of the entry is unknown too, and the
 * rest of the list cannot be read.
 */
BOOL dt_take_reference(struct DeviceTreeBase *DeviceTreeBase, struct dt_cells *list, CONST_STRPTR cells_name,
                       struct DTReference *reference)
{
    struct dt_cells phandle;
    struct dt_cells args = { .at = NULL, .count = 0 };
    APTR key = NULL;

    if (!dt_take_cells(list, 1, &phandle))
        return FALSE;

    if (*phandle.at != DT_PHANDLE_NONE)
    {
        key = DT_FindKeyByPHandle(*phandle.at);
        if (cells_name != NULL)
        {
            const struct dt_cells count = dt_property_cells(DeviceTreeBase, key, cells_name);

            if (count.count == 0 || !dt_take_cells(list, *count.at, &args))
                return FALSE;
        }
    }
    *reference = (struct DTReference){ .key = key, .args = (const ULONG *)args.at, .cells = args.count };
    return TRUE;
}

/**
 * L_GetReference() - Get an entry of a property that refers to other nodes.
 * @key: the node that has the property (A0).
 * @propname: the property's name, for example "gpios" (A1).
 * @cells_name: the property of the other node that contains the number of arguments, for example
 *              "#gpio-cells"; NULL if the property is a list of phandles without arguments (A2).
 * @index: the number of the entry, from 0 (D0).
 * @reference: receives the node and the arguments (A3).
 * @DeviceTreeBase: the resource (A6).
 *
 * Return: DTERR_OK; DTERR_NOT_FOUND if there is no such entry, if it is empty, or if it or one before it
 * cannot be read. Then @reference is not changed.
 */
LONG L_GetReference(REGARG(of_node_t *key, "a0"), REGARG(CONST_STRPTR propname, "a1"),
                    REGARG(CONST_STRPTR cells_name, "a2"), REGARG(ULONG index, "d0"),
                    REGARG(struct DTReference *reference, "a3"),
                    REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    struct dt_cells list = dt_property_cells(DeviceTreeBase, key, propname);
    struct DTReference found;

    /* The entries can have different lengths, so read them one by one up to the requested one */
    do
    {
        if (!dt_take_reference(DeviceTreeBase, &list, cells_name, &found))
            return DTERR_NOT_FOUND;
    } while (index-- != 0);

    if (found.key == NULL)
        return DTERR_NOT_FOUND;
    *reference = found;
    return DTERR_OK;
}

/**
 * L_GetPropULONG() - Read a property that consists of one number.
 * @key: the node (A0).
 * @propname: the property's name (A1).
 * @def_val: the value to return if the property is missing or empty (D0).
 * @DeviceTreeBase: the resource (A6).
 *
 * Return: the property's first cell, or @def_val.
 */
ULONG L_GetPropULONG(REGARG(of_node_t *key, "a0"), REGARG(CONST_STRPTR propname, "a1"), REGARG(ULONG def_val, "d0"),
                     REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    return dt_property_value(DeviceTreeBase, key, propname, def_val);
}

/**
 * L_IsPinFree() - Test whether a driver may take a pin of a GPIO controller.
 * @controller: the node of the controller (A0).
 * @pin: the pin, from 0 (D0).
 * @DeviceTreeBase: the resource (A6).
 *
 * Return: TRUE; FALSE if "gpio-reserved-ranges" of the controller contains the pin, or if @controller is
 * NULL.
 */
LONG L_IsPinFree(REGARG(of_node_t *controller, "a0"), REGARG(ULONG pin, "d0"),
                 REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    struct dt_cells ranges = dt_property_cells(DeviceTreeBase, controller, "gpio-reserved-ranges");
    struct dt_cells range;

    while (dt_take_cells(&ranges, DT_PIN_RANGE_CELLS, &range))
    {
        const uint32_t first = range.at[0];
        const uint32_t count = range.at[1];

        /* Compare the distance from the first pin, as first + count can overflow */
        if (pin >= first && pin - first < count)
            return FALSE;
    }
    return controller != NULL;
}
