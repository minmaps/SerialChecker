# Serial Checker

Minimal Windows app (C++ / Dear ImGui / Direct3D 11) that shows every hardware identifier of the machine in a clean black & white interface.

## Download

Grab `SerialChecker.exe` from the [latest release](../../releases/latest). It asks for administrator rights (needed for SMART / SCSI / ATA pass-through reads).

## What it reads

| Section | Source | Values |
|---|---|---|
| System, BIOS | SMBIOS (`GetSystemFirmwareTable`) | Manufacturer, product, serial, UUID, SKU, family, BIOS version |
| System → ACPI | ACPI tables (`GetSystemFirmwareTable('ACPI')`) | FADT OEM ID / table ID / revision, OEM Windows product key (MSDM) |
| Baseboard, Chassis | SMBIOS | Manufacturer, product, serial, asset tag |
| Processor | SMBIOS, CPUID | Model, SMBIOS Processor ID and serial, direct CPUID signature and feature flags, CPUID serial when supported, part number, socket |
| Memory | SMBIOS type 17 | Part number, serial, size, speed per module |
| TPM | TBS (`TPM2_GetCapability`, `TPM2_ReadPublic`), Platform Crypto Provider, registry | Manufacturer ID, firmware, RSA and ECC endorsement public keys in hex when available, RSA EK public key hashes, EK certificate, SRK / Windows AIK hashes |
| Disks | `IOCTL_STORAGE_QUERY_PROPERTY`, `SMART_RCV_DRIVE_DATA`, SCSI / ATA pass-through, NVMe Identify, `IOCTL_DISK_GET_DRIVE_LAYOUT_EX` | Model, serial through each path, WWN, firmware, capacity, GPT disk GUID / MBR signature, partition GUIDs |
| Volumes | `FindFirstVolume`, `GetVolumeInformation`, `FileIdInfo` | Volume serial (32-bit, and 64-bit for NTFS / ReFS) and GUID, including volumes without a drive letter |
| Network | `GetIfTable2`, NDIS OID, Bluetooth API, registry | Interface GUID, current and permanent MAC when reported, MAC override, Bluetooth radio address, DHCPv6 client DUID and its embedded MAC |
| USB | SetupAPI, hub IOCTLs (`IOCTL_USB_GET_DESCRIPTOR_FROM_NODE_CONNECTION`) | Product, VID / PID, manufacturer, serial from the device instance ID and from the device's own string descriptor |
| Monitors | EDID (SetupAPI) | Manufacturer, model, serial, ID serial, refresh rate |
| Graphics | DXGI, NVML, Vulkan | Vendor / device / subsystem IDs, GPU UUID (NVML for NVIDIA, Vulkan for any vendor), VRAM |
| Windows | Registry, LSA | MachineGuid, ProductId, DigitalProductId, InstallDate, BuildGUID, HwProfileGuid, SQM MachineId, SusClientId, machine SID, Computer Hardware IDs (CHID), every system UUID this install has booted on (`HKLM\SYSTEM\HardwareConfig`) |

Everything runs in user mode, no driver.

TPM key hashes are the SHA-256 of the RSA public key (DER), the same value as `PublicKeyHash` in `Get-TpmEndorsementKeyInfo -HashAlgorithm sha256`.

## Features

- Click any value to copy it to the clipboard.
- Export the full report to `.txt` or `.json`.
- Headless export: `SerialChecker.exe --export report.json` (or `.txt`).
- **Check (compare)**: highlights in green every value that changed since an export.
  1. Click **Export JSON** (saved on the Desktop by default).
  2. Later, click **Check**: the app re-reads the hardware and compares it with the newest `serials_*.json` on the Desktop. Changed values turn green with the old value struck through, new fields are tagged `NEW`, and the sidebar shows how many changes each section has.
  3. **Shift+Check** lets you pick another export file; **Clear** hides the comparison.
  4. Also available from the command line: `SerialChecker.exe --compare baseline.json`.
- **VG check** opens a comparison window for CPU, disk, network, SMBIOS, TPM, and Windows identifiers. It reuses the active baseline or loads the latest Desktop export. **Choose JSON** lets you select another export. Green marks a changed value and red marks an unchanged value. Unavailable values and fields missing from older exports appear in gray. Create a fresh JSON baseline to track fields introduced in this version.

## Build

Open `SerialChecker.sln` in Visual Studio 2026 (toolset v145) and build `Release | x64`. Dear ImGui 1.92.9 is vendored in `third_party/imgui`, no other dependency.

```
msbuild SerialChecker.sln /p:Configuration=Release /p:Platform=x64
```
