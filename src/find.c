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
 * dt_next() - Get the next node of the tree.
 * @DeviceTreeBase: the resource.
 * @node: the current node.
 *
 * Called repeatedly, it visits every node. A parent comes before its children.
 *
 * Return: the next node; NULL if @node is the last one.
 */
static APTR dt_next(struct DeviceTreeBase *DeviceTreeBase, APTR node)
{
    APTR next = DT_GetChild(node, NULL);
    APTR parent;

    /* No children: go to the next sibling. If there is none, go to the next sibling of the parent, and so on */
    while (next == NULL && (parent = DT_GetParent(node)) != NULL)
    {
        next = DT_GetChild(parent, node);
        node = parent;
    }
    return next;
}

/**
 * L_FindKeyByCompatible() - Find the next device of a type.
 * @prev: the node returned last; NULL for the first call (A0).
 * @name: the name to look for in "compatible" (A1).
 * @DeviceTreeBase: the resource (A6).
 *
 * Nodes that a driver must not use are skipped.
 *
 * Return: the node; NULL if there are no more.
 */
APTR L_FindKeyByCompatible(REGARG(of_node_t *prev, "a0"), REGARG(CONST_STRPTR name, "a1"),
                           REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    APTR node = prev != NULL ? dt_next(DeviceTreeBase, prev) : DT_OpenKey("/");

    while (node != NULL && !(DT_IsCompatible(node, name) && DT_IsAvailable(node)))
        node = dt_next(DeviceTreeBase, node);
    return node;
}

/**
 * L_FindKeyByPHandle() - Find a node by its phandle, the number by which other nodes refer to it.
 * @phandle: the number (D0).
 * @DeviceTreeBase: the resource (A6).
 *
 * Return: the node; NULL if no node has this phandle.
 */
APTR L_FindKeyByPHandle(REGARG(ULONG phandle, "d0"), REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    for (APTR node = DT_OpenKey("/"); node != NULL; node = dt_next(DeviceTreeBase, node))
    {
        const struct dt_cells own = dt_property_cells(DeviceTreeBase, node, "phandle");

        if (own.count != 0 && *own.at == phandle)
            return node;
    }
    return NULL;
}

/**
 * L_FindKeyByAlias() - Find a node by its name in /aliases.
 * @alias: the name, for example "ethernet0" (A0).
 * @DeviceTreeBase: the resource (A6).
 *
 * Return: the node; NULL if the alias or the node it refers to does not exist.
 */
APTR L_FindKeyByAlias(REGARG(CONST_STRPTR alias, "a0"), REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    CONST_STRPTR path = DT_GetPropValue(DT_FindProperty(DT_OpenKey("/aliases"), alias));

    return path != NULL ? DT_OpenKey(path) : NULL;
}

/**
 * L_IsCompatible() - Test whether a name is in a node's "compatible" list.
 * @key: the node (A0).
 * @name: the name, for example "brcm,bcm2711-gpio". It has to match a whole entry (A1).
 * @DeviceTreeBase: the resource (A6).
 *
 * Return: TRUE if it is in the list; FALSE if not, or if the node has no "compatible".
 */
LONG L_IsCompatible(REGARG(of_node_t *key, "a0"), REGARG(CONST_STRPTR name, "a1"),
                    REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    APTR property = DT_FindProperty(key, "compatible");
    const char *list = DT_GetPropValue(property);
    const ULONG length = DT_GetPropLen(property);

    for (ULONG pos = 0; pos < length;)
    {
        ULONG size = 0;

        while (pos + size < length && list[pos + size] != '\0')
            size++;
        /* Ignore an entry at the end of the property that has no terminating NUL */
        if (pos + size < length && _strcmp(list + pos, (const char *)name) == 0)
            return TRUE;
        pos += size + 1;
    }
    return FALSE;
}

/**
 * dt_is_string() - Test whether a property is equal to a string.
 * @DeviceTreeBase: the resource.
 * @property: the property.
 * @text: the string.
 *
 * Return: TRUE if they are equal.
 */
static BOOL dt_is_string(struct DeviceTreeBase *DeviceTreeBase, APTR property, const char *text)
{
    const char *value = DT_GetPropValue(property);
    const ULONG size = _strlen(text) + 1;

    if (DT_GetPropLen(property) != size)
        return FALSE;
    for (ULONG i = 0; i < size; i++)
    {
        if (value[i] != text[i])
            return FALSE;
    }
    return TRUE;
}

/**
 * L_IsAvailable() - Test whether a driver may use a node, according to its "status".
 * @key: the node (A0).
 * @DeviceTreeBase: the resource (A6).
 *
 * Return: TRUE if the node has no "status", or if it is "okay" or "ok"; FALSE for any other status and
 * if @key is NULL.
 */
LONG L_IsAvailable(REGARG(of_node_t *key, "a0"), REGARG(struct DeviceTreeBase *DeviceTreeBase, "a6"))
{
    APTR status = DT_FindProperty(key, "status");

    if (status == NULL)
        return key != NULL;
    /* The specification only allows "okay", but some old trees have "ok" */
    return dt_is_string(DeviceTreeBase, status, "okay") || dt_is_string(DeviceTreeBase, status, "ok");
}
