<div align="center">

# Scopefold

**Windows input logging and service diagnostics**

C11 &nbsp; · &nbsp; Win32 &nbsp; · &nbsp; UTF-8 text and JSON Lines

[Privacy](#privacy) &nbsp; / &nbsp; [Windows 11 test results](#windows-11-test-results) &nbsp; / &nbsp; [Documentation](#documentation)

</div>

---

Scopefold is a Windows keylogger. It records keyboard input alongside the active window title, application name, and process ID. It can also record clipboard text.

The program separates service diagnostics from desktop activity. The service log describes what happened to the program. The activity log contains what a person typed or copied.

| Component | Responsibility | Output |
| --- | --- | --- |
| `svc.exe` | Manages the desktop process and reports service state | Service diagnostics |
| `winkey.exe` | Records input and foreground application context | UTF-8 text or JSON Lines |

## Privacy

> [!WARNING]
> Both components run with SYSTEM privileges. Activity logs can contain passwords, private messages, access tokens, and confidential document titles.

Limit evaluation to isolated systems with synthetic data and informed consent from everyone involved. Keep activity logs and unredacted screenshots out of bug reports and source control.

## Windows 11 test results

These results come from an earlier Windows 11 test run with Microsoft C 19.29 and Windows SDK 10.0.19041. **The input test used software-generated keystrokes.** Physical keyboard input and session changes after signing out and back in remain unverified.

| Area | Recorded result |
| --- | --- |
| Build | Zero warnings with `/Wall /WX` |
| Service lifecycle | Installation, start, status, stop, and removal passed |
| Input records | The test entry included the window title, process name, and ID |
| Output formats | JSON Lines parsed successfully after switching from text |
| Log rotation | Three rotated files were present |

## Documentation

- [Architecture](docs/ARCHITECTURE.md) explains Windows session boundaries and failure modes.
