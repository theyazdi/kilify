# Kilify

Kilify is a Windows kill switch. A program or a domain you choose can leave only through the network adapter you pick. If that adapter is down, that program or domain stops. Everything else keeps working.

The window title is KillSwitch. The download is one file, `KillSwitch.exe`, for 64-bit Windows 10 and 11. There is no installer.

## Download

Get the built app from [Releases](https://github.com/theyazdi/kilify/releases), or use the `KillSwitch.exe` already in this repository.

## Use it

1. Open `KillSwitch.exe`.
2. Add a program, or add a domain such as `google.com`. Subdomains are included.
3. Pick the adapter that program or domain may use, such as Wi-Fi, Ethernet, or a VPN adapter.
4. Turn protection on and approve the administrator prompt.

Closing the window does not turn protection off. The icon stays beside the clock. Turn protection off from the window, or exit from the tray icon.

If the rules need to be removed and the window will not open, run this from an administrator prompt:

```bat
KillSwitch.exe --remove-all
```

The app can switch between English and Persian from its own menu.

## What it does

For a program, outbound traffic is blocked on every adapter except the one you picked. If that adapter is missing, the program cannot leave at all.

For a domain, the same idea applies to that name. While the chosen adapter is up, those addresses are steered out through it and blocked on the others. If the adapter is down, the name does not resolve and the known addresses are blocked.

Other programs and other sites are not limited.

## Limits

Windows Firewall matches addresses, not names. Kilify keeps the addresses it has seen for each domain and updates them while the app is running. Leave it running if the adapter may connect or disconnect.

A browser that uses its own encrypted DNS can learn a brand-new address before Kilify does. Addresses Kilify already knows stay blocked on the other adapters.

Some large sites share addresses between services. Blocking one name can also affect another service that uses the same address.

Turning protection on needs administrator rights, because the app writes Windows Firewall rules.

## Build

The sources are in `native`. From that folder, run `build.bat`.

You need Visual Studio Build Tools with the C++ workload, or [MSYS2](https://www.msys2.org/) with `mingw-w64-ucrt-x86_64-gcc`. The script writes `native\build\KillSwitch.exe`.

## License

[MIT](LICENSE)

---

## فارسی

Kilify یک کیل‌سوییچ برای ویندوز است. هر برنامه یا دامنه‌ای که انتخاب کنید فقط از کارت شبکه‌ای که خودتان تعیین کرده‌اید خارج می‌شود. اگر آن کارت قطع باشد، همان برنامه یا دامنه کار نمی‌کند. بقیه چیزها محدود نمی‌شوند.

فایل آماده `KillSwitch.exe` است و روی ویندوز ۱۰ و ۱۱ نسخه ۶۴بیتی اجرا می‌شود. نصب‌کننده ندارد. از [Releases](https://github.com/theyazdi/kilify/releases) دانلود کنید.

1. برنامه را باز کنید.
2. یک برنامه اضافه کنید، یا دامنه‌ای مثل `google.com`. زیردامنه‌ها هم شامل می‌شوند.
3. کارت شبکه را انتخاب کنید: وای‌فای، کابل، یا وی‌پی‌ان.
4. حفاظت را روشن کنید و درخواست مدیر سیستم را تأیید کنید.

بستن پنجره حفاظت را خاموش نمی‌کند. آیکون کنار ساعت می‌ماند. برای خاموش کردن، از خود پنجره حفاظت را خاموش کنید یا از آیکون سینی خارج شوید.

اگر پنجره باز نشد و قانون‌ها باید پاک شوند:

```bat
KillSwitch.exe --remove-all
```

زبان برنامه از منوی خودش بین فارسی و انگلیسی عوض می‌شود.
