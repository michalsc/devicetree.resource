/*
    Copyright © 2021 Michal Schulz <michal.schulz@gmx.de>
    https://github.com/michalsc

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#include <exec/types.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include <proto/expansion.h>

#include <libraries/configregs.h>
#include <libraries/configvars.h>

#include <common/compiler.h>

#include "devicetree.h"

extern UBYTE rom_end;

struct PutCharData {
    int position;
    char buffer[256];
};

static void putch(REGARG(UBYTE data, "d0"), REGARG(struct PutCharData* chdata, "a3"))
{
    chdata->buffer[chdata->position++] = data;
    /*
        Emu68 prints the string up to its NUL. A full buffer is handed over one
        byte early and terminated, otherwise the output ran past the buffer into
        whatever followed it on the stack (garbage every 256 characters).
    */
    if (data == 0 || chdata->position == sizeof(chdata->buffer) - 1) {
        chdata->buffer[chdata->position] = 0;
        *(char**)0xbfff04 = chdata->buffer;
        chdata->position = 0;
    }

#if USE_RAWPUTCHAR
    asm volatile("move.l 4.w, a6; jsr -516(a6)"::"d"(data):"a6");
#endif
}

void kprintf(REGARG(const char * msg, "a0"), REGARG(void * args, "a1")) 
{
    struct ExecBase *SysBase = *(struct ExecBase **)4UL;
    struct PutCharData data;
    data.position = 0;
    RawDoFmt(msg, args, (APTR)putch, (APTR)&data);
}

of_node_t * dt_build_node(of_node_t *parent, struct DeviceTreeBase *DeviceTreeBase)
{
    struct ExecBase *SysBase = DeviceTreeBase->dt_ExecBase;

    of_node_t *e = AllocMem(sizeof(of_node_t), MEMF_PUBLIC | MEMF_CLEAR);

    if (e != NULL)
    {
        if (parent != NULL)
        {
            e->on_next = parent->on_children;
            parent->on_children = e;
        }

        e->on_parent = parent;
        e->on_children = NULL;
        e->on_properties = NULL;
        e->on_name = (char *)DeviceTreeBase->dt_Data;
        DeviceTreeBase->dt_Data += (_strlen((char *)DeviceTreeBase->dt_Data) + 4) / 4;
        uint32_t tmp;

        while(1)
        {
            switch (tmp = *DeviceTreeBase->dt_Data++)
            {
                case FDT_BEGIN_NODE:
                {
                    dt_build_node(e, DeviceTreeBase);
                    break;
                }

                case FDT_PROP:
                {
                    of_property_t *p = AllocMem(sizeof(of_property_t), MEMF_PUBLIC | MEMF_CLEAR);
                    p->op_length = *DeviceTreeBase->dt_Data++;
                    p->op_name = &DeviceTreeBase->dt_Strings[*DeviceTreeBase->dt_Data++];
                    if (p->op_length)
                        p->op_value = DeviceTreeBase->dt_Data;
                    else
                        p->op_value = NULL;
                    p->op_next = e->on_properties;
                    e->on_properties = p;
                    DeviceTreeBase->dt_Data += (p->op_length + 3)/4;
                    break;
                }

                case FDT_NOP:
                    break;

                case FDT_END_NODE:
                    return e;

                default:
                    break;
            }
        }
    }

    return e;
}

of_node_t * dt_parse(void *dt, struct DeviceTreeBase *DeviceTreeBase)
{
    uint32_t token = 0;

    struct fdt_header *hdr = (struct fdt_header *)dt;

    if (hdr->magic == FDT_MAGIC)
    {
        DeviceTreeBase->dt_Strings = (char*)hdr + hdr->off_dt_strings;
        DeviceTreeBase->dt_Data = (uint32_t*)((char*)hdr + hdr->off_dt_struct);

        if (hdr->off_mem_rsvmap)
        {
            struct fdt_reserve_entry *rsrvd = (void*)((intptr_t)hdr + hdr->off_mem_rsvmap);

            while (rsrvd->address != 0 || rsrvd->size != 0) {
                rsrvd++;
            }
        }

        do
        {
            token = *DeviceTreeBase->dt_Data++;

            switch (token)
            {
                case FDT_BEGIN_NODE:
                    DeviceTreeBase->dt_Root = dt_build_node(NULL, DeviceTreeBase);
                    break;
                case FDT_PROP:
                {
                    break;
                }
                default:
                    break;
            }
        } while (token != FDT_END);
    }
    else
    {
        bug("[DTREE] Wrong magic %08lx found\n", hdr->magic);
        hdr = NULL;
    }

    return DeviceTreeBase->dt_Root;
}

/* The calls in the order of the SFD, from offset -6 on, and the end mark. A call keeps its place for good. */
static const APTR functionTable[] = {
    (APTR)&L_OpenKey,
    (APTR)&L_CloseKey,
    (APTR)&L_GetChild,
    (APTR)&L_FindProperty,
    (APTR)&L_GetProperty,
    (APTR)&L_GetPropLen,
    (APTR)&L_GetPropName,
    (APTR)&L_GetPropValue,
    (APTR)&L_GetParent,
    (APTR)&L_GetKeyName,
    (APTR)&L_FindPropertyRecursive,
    (APTR)&L_FindKeyByCompatible,
    (APTR)&L_FindKeyByPHandle,
    (APTR)&L_FindKeyByAlias,
    (APTR)&L_IsCompatible,
    (APTR)&L_IsAvailable,
    (APTR)&L_GetRegAddress,
    (APTR)&L_GetBusAddress,
    (APTR)&L_GetDMARange,
    (APTR)&L_GetInterrupt,
    (APTR)&L_GetPCIInterrupt,
    (APTR)&L_GetReference,
    (APTR)&L_GetPropULONG,
    (APTR)&L_FindDMARange,
    (APTR)&L_IsPinFree,
    (APTR)-1
};

#define FUNCTION_COUNT  (sizeof(functionTable) / sizeof(functionTable[0]) - 1)
#define BASE_NEG_SIZE   (FUNCTION_COUNT * LIB_VECTSIZE)

APTR Init(REGARG(struct ExecBase *SysBase, "a6"))
{
    struct DeviceTreeBase *DeviceTreeBase = NULL;
    struct ExpansionBase *ExpansionBase = NULL;
    struct CurrentBinding binding;

    APTR base_pointer = NULL;
    
    ExpansionBase = (struct ExpansionBase *)OpenLibrary("expansion.library", 0);
    GetCurrentBinding(&binding, sizeof(binding));

    base_pointer = AllocMem(BASE_NEG_SIZE + BASE_POS_SIZE, MEMF_PUBLIC | MEMF_CLEAR);

    if (base_pointer)
    {
        DeviceTreeBase = (struct DeviceTreeBase *)((UBYTE *)base_pointer + BASE_NEG_SIZE);
        MakeFunctions(DeviceTreeBase, (APTR)functionTable, 0);
        
        DeviceTreeBase->dt_Node.lib_Node.ln_Type = NT_RESOURCE;
        DeviceTreeBase->dt_Node.lib_Node.ln_Pri = 120;
        DeviceTreeBase->dt_Node.lib_Node.ln_Name = (STRPTR)deviceName;

        DeviceTreeBase->dt_Node.lib_NegSize = BASE_NEG_SIZE;
        DeviceTreeBase->dt_Node.lib_PosSize = BASE_POS_SIZE;
        DeviceTreeBase->dt_Node.lib_Version = DT_VERSION;
        DeviceTreeBase->dt_Node.lib_Revision = DT_REVISION;
        DeviceTreeBase->dt_Node.lib_IdString = (STRPTR)deviceIdString;

        DeviceTreeBase->dt_ExecBase = SysBase;
        DeviceTreeBase->dt_StrNull = "(null)";

        bug("[DTREE] Parsing device tree at %08lx\n", (ULONG)&rom_end);
        dt_parse(&rom_end, DeviceTreeBase);

        SumLibrary((struct Library*)DeviceTreeBase);
        AddResource(DeviceTreeBase);

        /* Add non-autoconfig memory to the system */
        Add_DT_Memory(SysBase, DeviceTreeBase);

        binding.cb_ConfigDev->cd_Flags &= ~CDF_CONFIGME;
        binding.cb_ConfigDev->cd_Driver = DeviceTreeBase;
    }

    CloseLibrary((struct Library*)ExpansionBase);

    return DeviceTreeBase;
}
