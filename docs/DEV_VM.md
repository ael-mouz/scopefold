# Windows 11 development VM

A Vagrant VM for the subject's C/C++ development requirements: MSVC `cl`, the
Windows SDK, and `nmake`. It is optional — any Windows machine with the Visual
Studio C++ build tools can build the project — but it gives a reproducible
environment, and it is the place to run the elevated service cycle that the
low-integrity development session cannot exercise.

The repository is shared into the guest at `C:\workspace\tinky-winkey`; edits in
the VM affect this repository directly.

## Start

On a Windows x64 host with hardware virtualization enabled, install Vagrant and
VirtualBox, then run from the repository root in PowerShell:

```powershell
$env:VAGRANT_HOME = Join-Path $PWD '.vagrant-home'
vagrant up --provider=virtualbox
```

Set `VAGRANT_HOME` as above each time you open a new host PowerShell session.
This keeps the downloaded box in this project's ignored `.vagrant-home`
directory and avoids host profile permission issues.

The first start downloads a large Windows box and the Visual Studio 2022 Build
Tools. Allow several tens of GB of free disk space and time for the downloads.
Defaults are 8 GB RAM and 4 CPUs; leave enough resources for the host. To
override before starting:

```powershell
$env:TINKY_VM_MEMORY = '6144'
$env:TINKY_VM_CPUS = '2'
vagrant up --provider=virtualbox
```

The VM window opens automatically. Use the **Tinky Developer Prompt** shortcut on
the guest desktop: it loads `vcvars64.bat` and changes to
`C:\workspace\tinky-winkey`. Guest Additions are supplied by the base box.
VirtualBox clipboard sharing and drag and drop are disabled.

Provisioning installs missing build tools and verifies them using a small C
program built through NMAKE with `/Wall /WX`. A failed installer or compiler
check fails provisioning. If installation requests a restart, run
`vagrant reload`.

For a remote PowerShell session, use `vagrant powershell`. Inside it, enter the
configured developer command shell with:

```powershell
cmd /k C:\TinkyTools\dev.cmd
```

## Build the project

From the Tinky Developer Prompt, build the project:

```bat
cd c
nmake /f Makefile
```

or run `c\build.cmd` from an ordinary prompt; it locates `vcvars64.bat` itself.
Or run `nmake` from the repository root; the root Makefile delegates to `c\`.

## Lifecycle

```powershell
vagrant status       # Inspect VM state
vagrant halt         # Shut down, preserving the guest disk
vagrant up           # Start again
vagrant provision    # Re-run setup and toolchain verification
vagrant reload       # Restart the guest
vagrant destroy      # Delete the guest and its private files (shared repo stays)
```

The box is a third-party Windows image maintained by gusztavvargadr, pinned to
version `2607.1.0`. Review its provenance and Microsoft's applicable Windows
evaluation/license terms before use; this setup does not supply a Windows
license. Defender and Windows security settings are left enabled. No project
service or keyboard capture program is installed or started by provisioning.

If Vagrant cannot write its default home directory, set a writable home for the
current PowerShell session before running any Vagrant commands:

```powershell
$env:VAGRANT_HOME = Join-Path $PWD '.vagrant-home'
```

Use that same home on subsequent runs so Vagrant can locate its downloaded
boxes.

## Interrupted download

An `end of response ... bytes missing` error means the box download ended early.
The [Vagrantfile](../Vagrantfile) retries failed transfers automatically. To
retry manually while reusing the project cache:

```powershell
$env:VAGRANT_HOME = Join-Path $PWD '.vagrant-home'
vagrant up --provider=virtualbox
```

Vagrant attempts to resume partial downloads less than 24 hours old when the
server supports byte ranges. Do not delete the cache or use `--clean` when
trying to resume. Avoid running two Vagrant downloads for this project at once.

References: [base box](https://packer.gusztavvargadr.me/images/windows-11/latest/),
[Microsoft unattended installer parameters](https://learn.microsoft.com/en-us/visualstudio/install/use-command-line-parameters-to-install-visual-studio?view=visualstudio).
