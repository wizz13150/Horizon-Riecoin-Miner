> Historical/sibling-platform reference only. The retained evidence and commands below apply to the release/platform they explicitly name, not the corrected Debian RC8 CPU/GPU binaries. Current usage is in the two CLI READMEs and BUILD.md; current qualification is in ../QUALIFICATION.json. Do not run Windows/Ubuntu installation commands from this Debian folder.

# Prerequisites and repair

## Using the portable binaries on a new Windows installation

Use x64 Windows 10 version 1809 or later, or Windows 11. Keep Windows updated. This is the baseline of the included [Qt generation](https://doc.qt.io/qt-6.10/supported-platforms.html), not a claim that every Windows edition was tested.

| Item | Needed to run? | Where it comes from |
|---|---|---|
| Windows PowerShell 5.1+ | Yes | Included with supported Windows |
| Qt, Python, application runtime DLLs | Yes | Included in the complete Horizon folder |
| NVIDIA display driver | GPU mining only | Install the correct official driver for your card and Windows version |
| CUDA Toolkit, C++ compiler, MSYS2 | No | Only needed to rebuild the sources |
| Pool account/payout configuration | Pool mining | Supplied by the user; never bundled personal defaults |
| Riecoin table storage | Riecoin | Approximately 1.7 GB generated locally; not part of the main download |

The CUDA engine requires NVIDIA capability 8.6 or newer. Device memory, driver features and kernels are checked separately during actual startup. CPU-only operation does not require an NVIDIA driver.

## Read-only detection and integrity checks

From the extracted package directory:

```powershell
powershell -NoProfile -File .\tools\Prerequisites.ps1
powershell -NoProfile -File .\tools\Prerequisites.ps1 -Action Verify
powershell -NoProfile -File .\tools\Prerequisites.ps1 -Component BuildTools
```

Detect is the default and makes no installations. Verify checks all manifest entries; Detect checks the essential runtime. JSON output identifies the OS baseline, missing/damaged files, NVIDIA inventory and optional system VC runtime. A missing build tool is not a reason to install a development environment just to run Horizon.

If your policy prohibits scripts, do not weaken the machine policy. Review the script and ask your administrator for the permitted execution method. The native Horizon launcher remains the normal application entry point. Do not run terminal commands copied from untrusted third-party instructions.

## Explicit install or repair

These actions are **not** run at application startup. The script asks for confirmation and supports `-WhatIf`. It never automatically reboots Windows. Installation paths were not exercised on the owners' working machines during packaging.

```powershell
# Preview only: nothing downloaded or executed.
powershell -NoProfile -File .\tools\Prerequisites.ps1 -Component VCRuntime -Action Install -WhatIf

# Optional system runtime troubleshooting, not normally required by this bundle.
powershell -NoProfile -File .\tools\Prerequisites.ps1 -Component VCRuntime -Action Install
powershell -NoProfile -File .\tools\Prerequisites.ps1 -Component VCRuntime -Action Repair
```

The VC installer is downloaded only from Microsoft's official permalink and must pass Authenticode validation for Microsoft. Windows may request administrator approval. Exit 3010 means a restart is requested; the script reports this without restarting. The switches follow [Microsoft's redistribution instructions](https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files?view=msvc-170), using the [official x64 runtime](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist?view=msvc-170).

For NVIDIA, first obtain the correct Windows driver from [NVIDIA's official driver page](https://www.nvidia.com/Download/index.aspx?lang=en-us). The script does not guess a desktop/notebook/enterprise installer or silently remove a working driver:

```powershell
powershell -NoProfile -File .\tools\Prerequisites.ps1 -Component NvidiaDriver -Action Install -InstallerPath C:\Downloads\your-official-nvidia-driver.exe
```

The file must have a valid NVIDIA signature. The vendor's interactive installer controls driver selection and reinstall options; `-Action Repair` also opens that installer rather than inventing an unsupported silent repair switch. The script does not automate its security/administrator dialogs.

## Repairing the package itself

Missing Qt/Python/application DLLs are repaired by extracting a complete verified package into a new folder. A global VC runtime repair cannot restore those files. Never download individual DLLs from third-party DLL sites. Keep your private profile and wallet separate; do not delete them to repair the program.

Use `-ReportPath` to save diagnostic JSON outside the public package. Review it before sharing: it can contain device identities and installation paths, although the tool does not read pool passwords or wallet credentials. Integrity hashes detect damage; an untrusted file and an equally untrusted manifest do not authenticate each other.

For compilation prerequisites, use [COMPILATION-WINDOWS.md](COMPILATION-WINDOWS.md). They are deliberately separate from runtime prerequisites.
