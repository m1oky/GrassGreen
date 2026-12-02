# `!hardware!` Library (PC Hardware Telemetry, v5.0)

The `!hardware!` library (aliases: `!hw!`, `!sysinfo!`, `!device!`) provides a high-level API for querying hardware telemetry across the system: CPU, RAM, storage drives (SSD/NVMe/HDD), network interfaces, GPU, motherboard, BIOS, and PCI bus.

It works both in hosted user mode (Windows / Linux) and in standalone OS kernel builds (**`--freestanding` / `--kernel` / `--multiboot`**).

---

## Including the Library

```grass
!GrassGreen!
!hardware!
```

---

## 1. Processor (CPU)

Queries CPU topology, cache sizes, clocks, utilization, virtualization, and temperature:

| Function | Returns | Description |
| :--- | :--- | :--- |
| `hw_cpu_vendor()` | `string` | CPU vendor ID (`"GenuineIntel"`, `"AuthenticAMD"`, `"TCGTCGTCGTCG"`) |
| `hw_cpu_brand()` / `hw_cpu_name()` | `string` | Full processor brand string |
| `hw_cpu_cores()` | `int` | Physical CPU core count |
| `hw_cpu_threads()` / `hw_cpu_logical()` | `int` | Logical thread count |
| `hw_cpu_sockets()` | `int` | Physical socket count |
| `hw_cpu_family()` | `int` | Microarchitecture family ID |
| `hw_cpu_base_freq()` | `int` (MHz) | Base CPU clock frequency |
| `hw_cpu_freq()` | `int` (MHz) | Current CPU clock frequency |
| `hw_cpu_usage()` | `int` (%) | Real-time CPU utilization (`0`–`100%`) |
| `hw_cpu_temp()` | `int` (°C) | CPU package temperature |
| `hw_cpu_cache_l1()` | `int` (KB) | L1 cache size |
| `hw_cpu_cache_l2()` | `int` (KB) | L2 cache size |
| `hw_cpu_cache_l3()` | `int` (KB) | L3 cache size |
| `hw_cpu_virt()` | `string` | Hardware virtualization status (`"Enabled"` / `"Включено"`) |
| `hw_uptime_sec()` | `int` (sec) | System uptime in seconds |
| `hw_uptime_str()` | `string` | Formatted uptime string (`"DD:HH:MM:SS"`) |
| `hw_rdtsc()` | `int` | Hardware Time-Stamp Counter (`RDTSC`) |

---

## 2. Memory (RAM)

Monitors capacity, usage, cached memory, speed, form factor, and module model:

| Function | Returns | Description |
| :--- | :--- | :--- |
| `hw_ram_total()` | `int` (MB) | Total physical RAM |
| `hw_ram_used()` / `proc_mem` | `int` (MB) | Used RAM in megabytes |
| `hw_ram_free()` | `int` (MB) | Free / available RAM |
| `hw_ram_cached()` | `int` (MB) | System cached memory |
| `hw_ram_speed()` | `int` (MHz) | RAM speed (e.g. `3200` MHz / MT/s) |
| `hw_ram_temp()` | `int` (°C) | Memory module temperature |
| `hw_ram_model()` | `string` | Module model and manufacturer (SMBIOS DMI Type 17) |
| `hw_ram_form()` | `string` | Memory form factor (`"DIMM"` / `"SODIMM"`) |

---

## 3. Storage Drives (DISK)

Queries NVMe/SSD/HDD drives, filesystems, throughput, and response latency:

| Function | Returns | Description |
| :--- | :--- | :--- |
| `hw_disk_model()` | `string` | Drive model string (e.g. `"SAMSUNG MZVLQ512HALU"`) |
| `hw_disk_type()` | `string` | Drive type (`"NVMe SSD"`, `"SATA SSD"`, `"HDD"`) |
| `hw_disk_size()` | `int` (GB) | Total drive capacity |
| `hw_disk_free()` | `int` (GB) | Free space on drive |
| `hw_disk_format()` | `string` | Filesystem format (`"NTFS"`, `"FAT32"`, `"ext4"`) |
| `hw_disk_temp()` | `int` (°C) | Drive temperature |
| `hw_disk_read_speed()` | `int` (MB/s) | Read throughput |
| `hw_disk_write_speed()` | `int` (MB/s) | Write throughput |
| `hw_disk_resp_time()` | `int` (ms) | Average response latency |
| `hw_disk_usage()` / `hw_disk_active()` | `int` (%) | Disk active time (`0`–`100%`) |
| `hw_disk_is_system()` | `int` | `1` if this is the system boot drive |
| `hw_pagefile_total()` | `int` (MB) | Total pagefile / commit limit |
| `hw_pagefile_used()` | `int` (MB) | Used pagefile / commit total |

---

## 4. Network

Monitors active adapters, throughput, and IP addresses:

| Function | Returns | Description |
| :--- | :--- | :--- |
| `hw_net_adapter()` | `string` | Active network adapter name |
| `hw_net_type()` | `string` | Connection type (`"Ethernet"`, `"Wi-Fi"`, `"VPN/Tunnel"`) |
| `hw_net_ipv4()` | `string` | Local IPv4 address |
| `hw_net_ipv6()` | `string` | Adapter IPv6 address |
| `hw_net_recv_speed()` | `int` (Kbps) | Download speed |
| `hw_net_send_speed()` | `int` (Kbps) | Upload speed |
| `hw_net_recv_total()` | `int` (MB) | Total bytes received |
| `hw_net_send_total()` | `int` (MB) | Total bytes sent |

---

## 5. Graphics Processor (GPU)

Queries GPUs via Direct3D / DXGI and the PCI bus:

| Function | Returns | Description |
| :--- | :--- | :--- |
| `hw_gpu_name()` | `string` | GPU name (`"Radeon RX 580 Series"`, `"Intel UHD Graphics"`) |
| `hw_gpu_usage()` | `int` (%) | GPU core utilization (`0`–`100%`) |
| `hw_gpu_temp()` | `int` (°C) | GPU temperature |
| `hw_gpu_vram_total()` | `int` (MB) | Dedicated VRAM |
| `hw_gpu_vram_used()` | `int` (MB) | Used VRAM |
| `hw_gpu_vram_shared()` | `int` (MB) | Shared system video memory |

---

## 6. Motherboard, BIOS & PCI Bus

| Function | Returns | Description |
| :--- | :--- | :--- |
| `hw_board_vendor()` | `string` | Motherboard manufacturer |
| `hw_board_model()` | `string` | Motherboard model |
| `hw_bios_vendor()` | `string` | BIOS / UEFI vendor |
| `hw_bios_date()` | `string` | BIOS release date |
| `hw_bios_version()` | `string` | BIOS version |
| `hw_pci_count()` | `int` | Number of detected PCI bus devices |
| `hw_reboot()` | `void` | Hardware system reboot |

---

## Example

```grass
!GrassGreen!
!hardware!

int main() {
    gout << "=== SYSTEM MONITOR ===" << endl;
    gout << "CPU:     " << hw_cpu_brand() << " (" << hw_cpu_cores() << " cores, " << hw_cpu_threads() << " threads)" << endl;
    gout << "Clock:   " << hw_cpu_freq() << " MHz | Load: " << hw_cpu_usage() << "% | Temp: " << hw_cpu_temp() << "°C" << endl;
    gout << "RAM:     " << hw_ram_used() << " / " << hw_ram_total() << " MB (" << hw_ram_speed() << " MHz " << hw_ram_form() << ")" << endl;
    gout << "Disk:    " << hw_disk_model() << " [" << hw_disk_type() << "] " << hw_disk_size() << " GB" << endl;
    gout << "Network: " << hw_net_adapter() << " (" << hw_net_ipv4() << ")" << endl;
    gout << "GPU:     " << hw_gpu_name() << " | VRAM: " << hw_gpu_vram_total() << " MB | " << hw_gpu_temp() << "°C" << endl;
    return 0;
}
```
