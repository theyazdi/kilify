# Kilify

Kilify is a Windows kill switch. A program or a domain you choose can leave only through the network adapter you pick. If that adapter is down, that program or domain stops. Everything else keeps working.

The window title is KillSwitch. The download is `KillSwitch.exe` and `ksclock64.dll`, for 64-bit Windows 10 and 11. There is no installer. Keep both files in the same folder.

## Download

Get both files from [Releases](https://github.com/theyazdi/kilify/releases), or use the copies already in this repository.

## Use it

1. Open `KillSwitch.exe`.
2. Add a program, a domain such as `google.com`, or an IP address such as `192.168.111.243`. Subdomains of a domain are included.
3. Pick the adapter that entry may use, such as Wi-Fi, Ethernet, or a VPN adapter.
4. Turn protection on and approve the administrator prompt.

An IP address in the domain list leaves only through the adapter you picked, even while a VPN is connected. If that adapter is down, the address does not open.

**Ping from** checks one address or domain from the adapters you select. Only adapters that are up are listed. Each ping is sent out through that adapter, then the temporary route is removed.

Closing the window does not turn protection off. The icon stays beside the clock. Turn protection off from the window, or exit from the tray icon.

If the rules need to be removed and the window will not open, run this from an administrator prompt:

```bat
KillSwitch.exe --remove-all
```

The app can switch between English and Persian from its own menu.

## Clock

The Clock page gives one program its own time zone. Windows itself keeps your real time zone.

1. Open the Clock page.
2. Add a program and choose a zone, such as UAE, UK, or Berlin.
3. Close that program if it is already open, then press Run.

Only the copy started from here sees the selected local time and time zone. Universal time stays real. A program that reads the time from its own server still shows the Windows clock. `ksclock64.dll` has to sit next to `KillSwitch.exe`, or the Clock page cannot start the program.

## What it does

For a program, outbound traffic is blocked on every adapter except the one you picked. If that adapter is missing, the program cannot leave at all.

For a domain, the same idea applies to that name. While the chosen adapter is up, those addresses are steered out through it and blocked on the others. If the adapter is down, the name does not resolve and the known addresses are blocked.

An IP entry is steered the same way, without a name lookup. The address is blocked on every other adapter.

Other programs and other sites are not limited.

## Limits

Windows Firewall matches addresses, not names. Kilify keeps the addresses it has seen for each domain and updates them while the app is running. Leave it running if the adapter may connect or disconnect.

A browser that uses its own encrypted DNS can learn a brand-new address before Kilify does. Addresses Kilify already knows stay blocked on the other adapters.

Some large sites share addresses between services. Blocking one name can also affect another service that uses the same address.

Turning protection on needs administrator rights, because the app writes Windows Firewall rules.

## Build

The sources are in `native`. From that folder, run `build.bat`.

You need Visual Studio Build Tools with the C++ workload, or [MSYS2](https://www.msys2.org/) with `mingw-w64-ucrt-x86_64-gcc`. The script writes `KillSwitch.exe` and `ksclock64.dll`.

## License

[MIT](LICENSE)

---

## فارسی

Kilify یک کیل‌سوییچ برای ویندوز است. هر برنامه یا دامنه‌ای که انتخاب کنید فقط از کارت شبکه‌ای که خودتان تعیین کرده‌اید خارج می‌شود. اگر آن کارت قطع باشد، همان برنامه یا دامنه کار نمی‌کند. بقیه چیزها محدود نمی‌شوند.

فایل‌های آماده `KillSwitch.exe` و `ksclock64.dll` هستند و روی ویندوز ۱۰ و ۱۱ نسخه ۶۴بیتی اجرا می‌شوند. نصب‌کننده ندارد. هر دو را از [Releases](https://github.com/theyazdi/kilify/releases) بگیرید و در یک پوشه بگذارید.

1. برنامه را باز کنید.
2. یک برنامه اضافه کنید، یا دامنه‌ای مثل `google.com`، یا آی‌پی مثل `192.168.111.243`. زیردامنه‌های یک دامنه هم شامل می‌شوند.
3. کارت شبکه را انتخاب کنید: وای‌فای، کابل، یا وی‌پی‌ان.
4. حفاظت را روشن کنید و درخواست مدیر سیستم را تأیید کنید.

آی‌پی داخل همان فهرست فقط از کارت انتخاب‌شده خارج می‌شود، حتی اگر وی‌پی‌ان روشن باشد. اگر آن کارت قطع باشد، آن آدرس باز نمی‌شود.

دکمهٔ **پینگ از کارت** همان آدرس یا دامنه را از کارت‌هایی که انتخاب کنید امتحان می‌کند. فقط کارت‌های وصل در فهرست می‌آیند. پینگ واقعاً از همان کارت خارج می‌شود و مسیر موقت بعدش پاک می‌شود.

بستن پنجره حفاظت را خاموش نمی‌کند. آیکون کنار ساعت می‌ماند. برای خاموش کردن، از خود پنجره حفاظت را خاموش کنید یا از آیکون سینی خارج شوید.

اگر پنجره باز نشد و قانون‌ها باید پاک شوند:

```bat
KillSwitch.exe --remove-all
```

زبان برنامه از منوی خودش بین فارسی و انگلیسی عوض می‌شود.

## ساعت

صفحهٔ ساعت به یک برنامه منطقهٔ زمانی جدا می‌دهد. ساعت خود ویندوز عوض نمی‌شود.

1. صفحهٔ ساعت را باز کنید.
2. برنامه را اضافه کنید و منطقه را انتخاب کنید، مثل امارات، انگلیس، یا برلین.
3. اگر آن برنامه باز است اول ببندیدش، بعد Run را بزنید.

فقط نسخه‌ای که از اینجا اجرا شود ساعت محلی و منطقهٔ انتخاب‌شده را می‌بیند. زمان جهانی واقعی می‌ماند. اگر برنامه ساعت را از سرور خودش بگیرد، ساعت ویندوز را نشان می‌دهد. `ksclock64.dll` باید کنار `KillSwitch.exe` باشد، وگرنه صفحهٔ ساعت برنامه را باز نمی‌کند.
