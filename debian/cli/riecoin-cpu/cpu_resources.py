"""OS package inventory and config-first startup budgets; no ISA execution."""
import ctypes
import os
from pathlib import Path
import struct


def discover_packages(model):
    if os.name != 'nt':
        packages = {}
        for cpu in sorted(os.sched_getaffinity(0)):
            if cpu >= 1024:
                raise ValueError('This CPU engine supports OS logical CPU indexes below 1024')
            try:
                package = int(Path('/sys/devices/system/cpu/cpu{}/topology/physical_package_id'.format(cpu)).read_text())
            except (OSError, ValueError):
                package = -1
            if package < 0:
                package = -1
            row = packages.setdefault(package, dict(package_id=package, capacity=0,
                                      topology_known=package >= 0, name=model))
            row['capacity'] += 1
        if not packages:
            raise ValueError('No allowed CPU processors')
        return [packages[key] for key in sorted(packages)]
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.GetCurrentProcess.restype = ctypes.c_void_p
    kernel.GetCurrentThread.restype = ctypes.c_void_p
    kernel.GetLogicalProcessorInformationEx.argtypes = (ctypes.c_int, ctypes.c_void_p, ctypes.POINTER(ctypes.c_ulong))
    kernel.GetProcessAffinityMask.argtypes = (ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_size_t))
    kernel.GetThreadGroupAffinity.argtypes = (ctypes.c_void_p, ctypes.c_void_p)
    if struct.calcsize('P') != 8:
        raise ValueError('The CPU package inventory requires a 64-bit runtime')

    def records(relation):
        size = ctypes.c_ulong()
        kernel.GetLogicalProcessorInformationEx(relation, None, ctypes.byref(size))
        if ctypes.get_last_error() != 122 or not size.value:
            raise ValueError('CPU package topology is unavailable')
        storage = ctypes.create_string_buffer(size.value)
        if not kernel.GetLogicalProcessorInformationEx(relation, storage, ctypes.byref(size)):
            raise ValueError('CPU package topology could not be read')
        raw = storage.raw[:size.value]
        at = 0
        result = []
        while at < len(raw):
            if len(raw)-at < 32:
                raise ValueError('Truncated CPU topology record')
            kind, length = struct.unpack_from('<II', raw, at)
            count = struct.unpack_from('<H', raw, at+30)[0]
            if kind != relation or length < 32 or at+length > len(raw) or not count or count > (length-32)//16:
                raise ValueError('Invalid CPU topology record')
            slots = set()
            for index in range(count):
                mask, group = struct.unpack_from('<QH', raw, at+32+index*16)
                slots.update((group, bit) for bit in range(64) if mask & (1 << bit))
            result.append(slots)
            at += length
        return result

    # A processor group is not a socket. Package masks determine the IDs.
    masks = sorted(records(3), key=lambda value: min(value))
    owners = {}
    for package, slots in enumerate(masks):
        for locator in slots:
            if locator in owners:
                raise ValueError('Overlapping CPU package masks')
            owners[locator] = package
    allowed, system = ctypes.c_size_t(), ctypes.c_size_t()
    current = ctypes.create_string_buffer(16)
    if not kernel.GetThreadGroupAffinity(kernel.GetCurrentThread(), current):
        raise ValueError('Current CPU processor group is unavailable')
    group = struct.unpack_from('<H', current.raw, 8)[0]
    restricted = (kernel.GetProcessAffinityMask(kernel.GetCurrentProcess(), ctypes.byref(allowed), ctypes.byref(system))
                  and allowed.value and allowed.value != system.value)
    capacities = {}
    for slots in records(0):
        for locator in slots:
            if restricted and (locator[0] != group or not allowed.value & (1 << locator[1])):
                continue
            if locator not in owners:
                raise ValueError('CPU core has no physical package')
            package = owners[locator]
            capacities[package] = capacities.get(package, 0)+1
    if not capacities:
        raise ValueError('No allowed CPU processors')
    return [dict(package_id=key, capacity=capacities[key], topology_known=True, name=model)
            for key in sorted(capacities)]


def startup_plan(profile, inventory, override=None):
    """Every config field has an effect or is rejected; excluded CPUs stay visible."""
    settings = profile.get('cpu', dict(count='auto', devices=[dict(id='all', threads='auto')]))
    if not isinstance(settings, dict) or set(settings) != {'count', 'devices'}:
        raise ValueError('cpu must contain exactly count and devices')
    count = settings['count']
    if count != 'auto' and (type(count) is not int or count < 1):
        raise ValueError('cpu.count must be auto or a positive integer')
    devices = settings['devices']
    if not isinstance(devices, list) or not devices:
        raise ValueError('cpu.devices must be a nonempty list of id/threads entries')
    numbered = [dict(row, device_id=index+1) for index,row in enumerate(inventory)]
    available = {row['device_id']: row for row in numbered}
    if len(available) != len(inventory):
        raise ValueError('CPU inventory contains duplicate IDs')
    requests = {}
    all_devices = len(devices) == 1 and isinstance(devices[0], dict) and devices[0].get('id') == 'all'
    for entry in devices:
        if not isinstance(entry, dict) or set(entry) != {'id', 'threads'}:
            raise ValueError('Each CPU device must contain exactly id and threads')
        device, threads = entry['id'], entry['threads']
        if threads != 'auto' and (type(threads) is not int or threads < 0):
            raise ValueError('CPU threads must be auto or a nonnegative integer')
        ids = sorted(available)[:len(available) if count == 'auto' else count] if all_devices else [device]
        if not all_devices and (type(device) is not int or device not in available):
            raise ValueError('CPU device ID is not in the detected package inventory')
        for device_id in ids:
            if device_id in requests:
                raise ValueError('CPU device IDs must be unique')
            capacity = available[device_id]['capacity']
            requested = max(1, capacity//2) if threads == 'auto' else threads
            if requested > capacity:
                raise ValueError('CPU thread count exceeds its allowed capacity')
            requests[device_id] = requested
    if count != 'auto' and (count > len(available) or count != len(requests)):
        raise ValueError('cpu.count must match the selected detected CPUs')
    if override is not None:
        if type(override) is not int or not 1 <= override <= sum(available[key]['capacity'] for key in requests):
            raise ValueError('Threads exceed the selected CPU capacity')
        requests = dict.fromkeys(requests, 0)
        for _ in range(override):
            # Distribute a legacy total override across packages, not group IDs.
            key = min((key for key in requests if requests[key] < available[key]['capacity']),
                      key=lambda key: (requests[key], key))
            requests[key] += 1
    if not sum(requests.values()):
        raise ValueError('At least one CPU thread must be enabled')
    rows = [dict(row, eligible=row['device_id'] in requests,
                 requested=requests.get(row['device_id'], 0), owned=0, applied=False)
            for row in numbered]
    return dict(packages=rows, threads=sum(requests.values()),
                capacity=sum(row['capacity'] for row in rows if row['eligible']),
                packages_env=','.join(str(available[key]['package_id']) for key in sorted(requests)),
                budgets_env=','.join('{}:{}'.format(available[key]['package_id'], requests[key]) for key in sorted(requests)))
