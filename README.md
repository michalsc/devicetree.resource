# devicetree.resource

Read-only access to the device tree handed over by the Raspberry Pi firmware, from AmigaOS under Emu68. The resource is
embedded in the Emu68 ROM: nothing to install, only the headers to copy to your SDK.

The firmware passes the tree as a Flattened Device Tree (FDT), a binary blob. It is parsed once at boot into a tree of nodes,
each with its properties. Keys and properties are plain pointers which
stay valid until reboot.

## Usage

```c
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/devicetree.h>

APTR DeviceTreeBase;

if (DeviceTreeBase = OpenResource("devicetree.resource"))
{
    APTR key = DT_OpenKey("/soc");
    APTR prop;

    if (key)
    {
        /* Walk the children of /soc */
        APTR child = NULL;

        while (child = DT_GetChild(key, child))
            Printf("%s\n", DT_GetKeyName(child));

        /* Read a property; cells are big-endian */
        if (prop = DT_FindProperty(key, "compatible"))
            Printf("compatible: %s\n", DT_GetPropValue(prop));

        DT_CloseKey(key);
    }
}
```

A resource is never closed: it is always there, in the ROM. A node name without unit address (`serial`) also matches
`serial@7e201000` in `DT_OpenKey()`.

## Version 2.0

New calls save a driver from reading `reg`, `ranges`, `dma-ranges` and `interrupt-map` itself. They find a node by
`compatible`, phandle or alias, test its `compatible` and `status`, and return its register addresses, DMA ranges and
interrupts. They also follow references to other nodes (`gpios`, `clocks`), read numbers, and tell whether a GPIO pin is free
for a driver. Structures and error codes are in `resources/devicetree.h`. The older calls did not change.

This program gets the registers of the Ethernet controller of a Raspberry Pi 4:

```c
#include <dos/dos.h>
#include <exec/libraries.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/devicetree.h>
#include <resources/devicetree.h>

APTR DeviceTreeBase;

int main(void)
{
    APTR key, address;
    ULONG size;
    LONG error;

    /* OpenResource() does not check the version, and version 1 does not have these calls */
    DeviceTreeBase = OpenResource("devicetree.resource");
    if (DeviceTreeBase == NULL || ((struct Library *)DeviceTreeBase)->lib_Version < 2)
    {
        Printf("This program needs devicetree.resource 2.0\n");
        return RETURN_FAIL;
    }

    key = DT_FindKeyByCompatible(NULL, "brcm,bcm2711-genet-v5");
    if (key == NULL)
    {
        Printf("Device not found\n");
        return RETURN_FAIL;
    }

    /* The first entry of "reg", as an address that 68k code can use */
    error = DT_GetRegAddress(key, 0, &address, &size);
    if (error != DTERR_OK)
    {
        Printf("No register address, error %ld\n", error);
        return RETURN_FAIL;
    }

    Printf("%s: registers at $%08lx, %ld bytes\n", DT_GetKeyName(key), address, size);
    return RETURN_OK;
}
```

The calls that return an address (`DT_GetRegAddress()`, `DT_GetBusAddress()`, `DT_GetDMARange()`, `DT_FindDMARange()`) need
an Emu68 whose tree has the property `guest-ranges` in `/emu68`. On others they return `DTERR_NO_GUEST_RANGES`.

See `Autodocs/devicetree.doc` for the full function reference.

## Build

`mkdir build && cd build && cmake .. && make`, with the m68k-amigaos gcc and `sfdc` in the path. `build/include/` gets the
prototypes, pragmas and inlines made from `sfd/devicetree_lib.sfd` and a copy of `resources/devicetree.h`, and `build/FD/` the
`.fd` file.
