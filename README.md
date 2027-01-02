# Elo VPN

**A private network between friends, with no company in the middle.** Elo joins Linux and Windows computers in different homes as if they were on the same local network, to play, share files or reach any service. The connection goes straight from one PC to the other, encrypted with WireGuard.

Elo is a free and open source alternative to Hamachi and Radmin VPN, with a real Linux version. There is no account, no company server that knows your network, and no relay of a company that carries your traffic. A friend of both [helps two PCs find each other](#help-from-a-friend), and carries their traffic only after accepting to lend the Internet.

<p align="center"><img src="docs/images/tour.gif" width="800" alt="Tour of Elo: the list of friends, the code and the invitation, the chat with files, and a group call with two shared screens"></p>

**[Download for Windows](#windows-10-and-11)** or **[install on Linux](#linux)**, then [invite a friend](#how-to-use).

- [How it compares](#how-it-compares)
- [Install](#install)
- [How to use](#how-to-use)
- [Profile photos](#profile-photos)
- [Chat and files](#chat-and-files)
- [Voice calls](#voice-calls)
- [Screen sharing](#screen-sharing)
- [Remote access](#remote-access)
- [Groups](#groups)
- [The tray icon](#the-tray-icon)
- [Sounds and notices](#sounds-and-notices)
- [Plugins](#plugins)
- [How it works](#how-it-works)
- [Connection methods](#connection-methods)
- [Help from a friend](#help-from-a-friend)
- [Invitations](#invitations)
- [Encryption](#encryption)
- [Protection of your PC](#protection-of-your-pc)
- [Updates](#updates)
- [Limits](#limits)
- [Command line](#command-line)
- [Build and test](#build-and-test)

## How it compares

| | Elo | Hamachi | Radmin VPN | ZeroTier | Tailscale |
|---|---|---|---|---|---|
| Linux | Yes, with window and tray | Command line | No | Yes | Yes |
| Windows | 10 and 11 | Yes | Yes | Yes | Yes |
| macOS and phones | No | macOS | No | Yes | Yes |
| Open source | Yes, GPL | No | No | Yes, except the controller (source available) | Yes, except the server and some apps |
| Who runs the network | You and your friends | LogMeIn | Famatech | ZeroTier, or your own controller | Tailscale, or your own Headscale |
| Carries broadcasts, so games find each other | Yes | Yes | Yes | Yes | No |
| Free plan | Everything, 255 members in a network | 5 computers in a network | Everything | 10 devices, 1 network, not for commercial use | 6 users, not for commercial use |
| Voice calls and screen sharing | Yes | No | No | No | No |
| Use the PC of a friend, with mouse, keyboard and controller | Yes | No | With another program, Radmin | No | No |

Checked in December 2026 against the pages of [Hamachi](https://vpn.net/), [Radmin VPN](https://www.radmin-vpn.com/), [ZeroTier](https://www.zerotier.com/pricing/) and [Tailscale](https://tailscale.com/pricing). If something is wrong or changed, please [open an issue](https://github.com/Kxinha/Elo-VPN/issues).

**When another one fits better.** Elo is new, and [nobody outside the project has audited it](#encryption). ZeroTier and Tailscale have years of use, run on phones and macOS, and have relays of their own for when no direct path exists. For a company, or to reach a server from anywhere, choose one of them. Elo is for a group of friends who want a network of their own.

## Install

**Already have Elo?** Open it. When there is a newer version, that is all it shows: select **Update now** and approve the system prompt. Elo [installs the update and reopens](#updates) on Windows and Linux. Friends only connect with the same version, so everybody has to update.

### Windows 10 and 11

**[Download Elo for Windows (.zip)](https://raw.githubusercontent.com/Kxinha/Elo-VPN/updates/v0.29.1/elo-vpn-0.29.1-windows.zip)** or [get the installer directly (.exe)](https://raw.githubusercontent.com/Kxinha/Elo-VPN/updates/v0.29.1/elo-vpn-0.29.1-windows-setup.exe). Both downloads contain the same installer. You can also get them from [GitLab](https://gitlab.com/kxinha/Elo-VPN/-/tree/updates/v0.29.1).

| System | Version installed |
|---|---|
| Windows 10, version 1809 or later, 32-bit | x86 |
| Windows 10, version 1809 or later, 64-bit | x64 |
| Windows 11, 64-bit | x64 |

1. If you downloaded the ZIP, extract it first. Open `elo-vpn-0.29.1-windows-setup.exe`.
2. Confirm the administrator prompt to install the service and virtual network adapter. The installer chooses the right version automatically.
3. Open Elo from the Start menu or the icon next to the clock. You can use it as a regular user. Leave Windows Firewall on.

The installer has no Authenticode signature, so Windows SmartScreen may warn you about an unknown publisher. Check the file against the project's [signed release checksums](#updates) before continuing.

To install silently, run `elo-vpn-0.29.1-windows-setup.exe /S` as administrator. To remove Elo, open **Settings → Apps → Elo → Uninstall**. The uninstaller lets you choose whether to delete your networks, friends and keys.

<p align="center"><img src="docs/images/windows.png" width="640" alt="Elo on Windows 11 with a Linux friend, a chat and the offer to watch a screen"></p>

We tested Windows 10 22H2 (32-bit and 64-bit) and Windows 11 x64 against Linux. Windows Firewall and Microsoft Defender were enabled on the Windows VMs.

### Linux

| You want | Command |
|---|---|
| Install or update | `curl -fsSL https://raw.githubusercontent.com/Kxinha/Elo-VPN/main/install.sh \| sh` |
| Download from GitLab | `curl -fsSL https://gitlab.com/kxinha/Elo-VPN/-/raw/main/install.sh \| ELO_MIRROR=gitlab sh` |
| A certain version | `curl -fsSL https://raw.githubusercontent.com/Kxinha/Elo-VPN/main/install.sh \| ELO_VERSION=0.29.1 sh` |
| Remove, keep networks and keys | `curl -fsSL https://raw.githubusercontent.com/Kxinha/Elo-VPN/main/install.sh \| sh -s -- uninstall` |
| Remove everything | `curl -fsSL https://raw.githubusercontent.com/Kxinha/Elo-VPN/main/install.sh \| sh -s -- uninstall --purge` |

The installer picks the package of your system, checks its SHA256, checks the signature of the release when OpenSSL 3 is present, and hands the package to your package manager. The packages are also in the updates folders on [GitHub](https://github.com/Kxinha/Elo-VPN/tree/updates/v0.29.1) and [GitLab](https://gitlab.com/kxinha/Elo-VPN/-/tree/updates/v0.29.1).

| Package | Tested on |
|---|---|
| `.pkg.tar.zst` | Arch Linux |
| `.deb` | Debian 12 and 13, Ubuntu 22.04, 24.04 and 26.04 |
| `.rpm` | Fedora 43, 44 and 45, openSUSE Leap 15.6 and 16.0, openSUSE Tumbleweed, AlmaLinux 9 and 10 |

Each of these was installed, used, updated from inside the app and removed in a container with its own systemd. Fedora 45 (SELinux enforcing, firewalld) and Ubuntu 24.04 (ufw) were also connected to each other as virtual machines, and restarted. Derivatives should work the same way. AlmaLinux 9 needs the EPEL repository, for Qt 6.

On Linux Elo needs a 64 bit x86 PC, systemd, and a kernel with WireGuard and VXLAN (every distro above has both). On GNOME the tray icon needs the AppIndicator extension; without it, open Elo from the menu of applications.

## How to use

1. Press **New network** and give it a name.
2. Your friend presses **Join** and sends you the code that appears.
3. You paste that code, press **Create invitation** and send the invitation back.
4. Your friend pastes it. You see the name and the photo of who asks to get in, and press **Accept**. The window says when your friend is really connected.

The request goes straight to your PC, but many routers block calls that they do not expect. When it does not arrive in 15 seconds, Elo shows your friend a **reply code**. You paste it in the same window, and then the name and the photo appear for you to accept.

**Accepted but still waiting?** After 15 seconds, the owner can choose **Copy confirmation code** in the invitation window or right-click the new member in the list. Send the code privately. Your friend has 15 minutes to paste it under **Already accepted?** and press **Confirm membership**. To reopen that window, right-click the pending network and choose **Follow the request**.

Keep Elo open on both PCs while they retry. The code can finish joining the network even with just two PCs. You still need a working path to play or chat.

Each new member needs one invitation, from the owner of the network. The other members are introduced automatically, and they keep finding each other even when the owner is offline.

The code of your friend changes each time Elo opens. An invitation works only while that Elo stays open; after it was pasted, both can restart.

Every PC gets a fixed IPv4 address that starts with `10.66` and a fixed IPv6 address that starts with `fd66:e10::`. Use them in games and programs as you would use an address of your local network. The IPv6 address works even when neither provider has IPv6. A double click on a friend opens the chat.

What the list says about each friend:

| In the list | What it means |
|---|---|
| Green dot | Connected directly, PC to PC |
| Yellow dot | Connected through the Internet of another friend, [the relay](#help-from-a-friend) |
| **Connecting…** | Elo is trying the [methods](#connection-methods), the best one first |
| **Could not connect** | Your friend has Elo open, every method had its time and no port answered. Point at the line to read what helps. Elo keeps trying |
| **Both networks block direct connections** | Both routers use a random port for every connection, and there is no IPv6 on both sides |
| **Has an old or changed Elo** | That PC is there, but its Elo is an old version, or a copy that somebody changed. [Only the same Elo connects](#the-same-elo-on-both-sides) |
| **Has a newer Elo than yours** | Your PC needs the [update](#updates) too. Elo asks for it by itself |
| **Has an Elo that is not official** | The same version, but not a package of this project |
| **Offline** | Nobody heard of that PC |

To say **Could not connect**, Elo needs the word of the other PC: it knocked at your port, or it answered through a friend of both. Without that it says **Offline**.

With more than one network, a right click on its name has **Move up** and **Move down**. The order is yours: it stays on this PC and nobody else sees it.

A right click on a friend copies either address, shares your screen, asks for [remote access](#remote-access), and has **Ping**, which measures the delay once a second, and **Properties**, with the addresses, the [connection method](#connection-methods), the ports, the speed, the traffic and the version of Elo on that PC.

Select **?** beside **Method** to see how Elo connected to this friend. **Local** is the port on your PC. **Remote** is the port your PC reaches, which may be different from the one on the other PC because of NAT. For IPv4 over UDP the explanation can also show which source port your friend saw during the test. If that address and port match a mapping on your router, Elo names the protocol that opened it. Public IP addresses stay hidden. A relay has no direct ports to show.

When there is no direct connection, **Reason** says why. Its **?** lists the methods that Elo tried, says whether a port answered, and tells what opens a direct path between the two of you: which side has no IPv6, or that a port has to be open in one of the routers.

<p align="center">
  <img src="docs/images/window.png" width="300" alt="Elo window with two networks and the friends of each one">
  &nbsp;&nbsp;
  <img src="docs/images/invite.png" width="330" alt="Invitation made for one friend, and the field for the reply code">
</p>

<p align="center">
  <img src="docs/images/friend.png" width="330" alt="Properties of a friend with addresses, connection, traffic and version">
  &nbsp;&nbsp;
  <img src="docs/images/ping.png" width="300" alt="Ping dialog with the delay of each second as bars">
</p>

<p align="center">
  <img src="docs/images/join.png" width="330" alt="Dialog to join, with the code to send and the field for the invitation">
  &nbsp;&nbsp;
  <img src="docs/images/network.png" width="330" alt="Network tab of the settings with the list of allowed ports">
</p>

<p align="center">
  <img src="docs/images/settings.png" width="330" alt="General tab of the settings with the name and the folder for files">
  &nbsp;&nbsp;
  <img src="docs/images/about.png" width="330" alt="About tab with the version, the owner of the project and the links">
</p>

## Profile photos

Click the circle beside your name or open **Settings → General → Profile photo**. Choose a JPG, PNG or BMP, drag the photo to position it, adjust the zoom and click **Save**. To go back to your initial, click **Remove** and **Save**.

Your profile photo is shared across all networks on this PC. Friends see it next to your name in the list, in chat and in **Properties**.

Elo saves a 96 × 96 pixel crop on your PC. It sends only the pixels inside the circle directly to members through the encrypted tunnel. The original file, its name and its metadata stay on your PC. Friends’ copies live in memory while the service runs. A change or removal reaches offline friends when they reconnect.

## Chat and files

<p align="center"><img src="docs/images/chat.png" width="330" alt="Chat with a friend, with messages, a file on its way and a file that waits for the answer">
  &nbsp;&nbsp;
  <img src="docs/images/media.png" width="330" alt="Chat with a video that is playing in it and a song"></p>

Click the balloon next to a friend. The chat works only while both of you are online and connected, since there is no server that could keep a message for later.

- **Messages** go through the encrypted tunnel, straight to the PC of your friend. They live in memory while Elo is open and are never written to the disk.
- **Files** of any kind and size can be sent with the clip, by dropping them on the chat, or with `Ctrl+V`. By default your friend sees the name and size and clicks **Accept** to start the transfer. Either of you can cancel.
- **Auto-download files** is off by default. In **Settings → Network**, read the warning and click **Enable** to turn it on. Elo will save new files from all private chats and groups without a warning or confirmation before each download, even when Elo is in the tray. Only enable it if you trust everyone in your networks. Elo remembers your choice for your user on this PC. Earlier offers still wait for your answer.
- **Screenshots and copied pictures**: press `Ctrl+V` in the chat. They wait above the text, with an X to take one out, and go when you press `Enter`, with a message or without one. Copied files wait there too. Elo keeps a pasted picture in a folder of its own while the chat shows it, and deletes it later.
- **Pictures, GIFs, videos and sound** show up in the chat once they were accepted. Click a picture to see it on the whole screen. A video has a player with sound, a time line, volume and full screen, and waits for your click. Only the GIFs move by themselves, while you look at them.
- **Settings → General** lets you choose the folder for automatic downloads. **Ask where to save** applies when you click **Accept**. With it off, those files go to the same folder. Automatic downloads keep both copies if the name is already in use.
- **Speed**: Elo sets no limit. It depends on the upload of who sends and the download of who receives.
- Closing the window does not stop a file on its way. Quitting Elo does.

In full screen, `Esc` or `F` leaves it, the space bar pauses, the left and right arrows jump 5 seconds, the up and down arrows change the volume and `M` mutes.

| Shown in the chat | Kinds of file |
|---|---|
| Pictures | PNG, JPG, GIF, WebP, AVIF, BMP, TIFF, APNG |
| Videos | MP4, MKV, WebM, MOV, M4V, AVI, WMV, FLV, MPG, TS, 3GP, OGV, VOB, with H.264, H.265, AV1, VP9, VP8 and the older codecs |
| Sound | MP3, OGG, Opus, M4A, AAC, FLAC, WAV, WMA, AIFF, AMR |

Everything else, and what cannot be shown, stays a file with the button **Open folder**. On a slow PC turn off **Show media in the chat** in **Settings → General**: every file then comes as just a file, and Elo opens none of them.

What a friend sends is opened by `elo-media`, a separate program that [can do nothing else](#protection-of-your-pc). As with any file from the Internet, open with other programs only what you expected.

## Voice calls

Open a friend's chat and click the phone beside their name. When someone calls, click the notification or open Elo from the tray to answer or decline. The microphone only opens after acceptance.

- Use the microphone and speaker buttons to mute either side. Under audio settings, choose input and output devices, adjust the volume or enable **Hold to talk**. Hold the button in the chat while speaking.
- Closing the chat and main window keeps the call running. Click the tray icon, then **Return to call** to bring back the controls. Click **Hang up** or quit Elo to end it. Disconnecting the VPN or losing the connection for 15 seconds also ends the call.
- **Reduce the noise around me**, also in the audio settings, takes the sound of a fan, of the street or of an air conditioner out of your microphone. It is off by default, and uses about 1% of one processor core during the call. Your friends do not need a new version.
- Use headphones to prevent echo. Elo does no echo cancellation or recording. One call at a time. For more people, see [Groups](#groups).

Voice uses mono Opus at a target of 24 kbit/s in 20 ms frames. It uses the same direct WireGuard tunnel as chat, with no extra listening port. Audio devices run only during a call, and while something plays in the chat. Windows uses WASAPI. On Linux use PipeWire with the PulseAudio service or PulseAudio itself.

## Screen sharing

Show a friend your whole screen or a single program, with its sound. Open the chat and click the screen beside the phone, or right click the friend and choose **Share screen…**.

<p align="center"><img src="docs/images/share.png" width="520" alt="Share screen dialog on Windows with the screen and the open programs to choose from, the size of the picture, the frames per second and the list of sounds"></p>

1. Choose the size of the picture (720p, 1080p or native), the frames per second (15, 30, 60 or 120) and the sound.
2. On Windows, pick a screen or a program from the list. On Linux your desktop shows its own list after you press **Choose…**.
3. Your friend gets the offer and clicks **Watch**. Nothing leaves your PC before that.

A red **Stop** button stays in the chat, and the main window shows that you are sharing. Closing the windows does not stop it. Stopping, quitting, disconnecting or closing the shared program does.

**Change**, beside **Stop**, opens the same choices while you share. The size, the frames per second, the connection and the sound change with a click, and you can show another screen or window in the place of this one. Nothing stops, and your friend has nothing to do, also with an older version of Elo.

The picture opens in the window of the chat, beside the messages. A double click, `F` or `F11` switches to the whole screen, `Esc` leaves it, `M` mutes the sound. The arrow at the edge of the chat leaves only the picture in the window, and brings the chat back. The X at the top closes the screens. In a narrow window the picture goes above the messages.

**Show yours too** beside the picture of your friend starts your own screen, and both stay side by side in the same window. Before Elo 0.14.0 the picture opened in a window of its own.

- **Sound**: choose between this PC without the talk apps, the whole PC, only one program that is playing, such as the game, or none. If a program is missing from the list, make it play something and open the list again. When you show one window on Windows, the first choice is the sound of that program. Elo itself is never in it, so nobody hears their own voice back during a call.
- **Without the talk apps**, the default, leaves out Discord (also with Vencord), Vesktop, Fluxer, Element and others like them, while games and music go through. In a browser they cannot be told apart from the other pages. This, and the sound of only one program, need Windows 10 version 2004 or later, or PipeWire on Linux. Where that is missing, Elo says so and shares nothing.
- **During a call in another program**, Windows lowers everything else that plays. Elo undoes that in what it shares, about a second after the call starts, so your friend hears the game as loud as before. Programs that only play again what others play, such as SteelSeries Sonar and Voicemeeter, stay out, because the voices of the call would come back with them.
- **Connection**: a screen can use a lot of upload, so you choose how much of it Elo may take. **Full**, the default, gives the best picture, and can fill the connection. **Balanced** uses about half of what the picture could, and steps back as soon as packets start to wait, so that games, calls and the Wi-Fi of others at home keep working beside it. **Light** uses a quarter. The dialog shows the number before you start. Beside it you can also set a limit, for all who watch together.
- **Quality**: Elo sends VP9 video and stereo Opus audio. It measures how far behind your friend is and adjusts the picture to the connection. A still screen uses almost no data. In the lab, 1080p arrived about 35 ms late at 30 frames per second, and about 11 ms late at 120 with a picture as busy as a game.
- **Lost packets**: on Linux, the picture does not shrink on a connection that loses packets, such as a poor Wi-Fi. In the lab, with one packet in a hundred lost, 1080p at 60 frames per second still got its 17 Mbit/s and arrived about 57 ms late. Only the PC that shows its screen matters here.
- **120 frames per second**: made for games. The screen that is shown, and the one of your friend, need 120 Hz or more to make a difference. 1080p uses up to 33 Mbit/s of upload, and less when the connection does not have it. A PC that cannot keep up sends fewer frames instead of getting late. On Windows 11 24H2 or later Elo asks Windows for the full rate. On older versions it depends on how many frames Windows delivers.
- **What it needs**: the picture is compressed by the processor, so it takes part of it on slow PCs. Windows 10 version 1903 or later, or Linux with Wayland, PipeWire and the screen sharing portal of the desktop. It was tested on KDE Plasma, GNOME and labwc. Sharing from X11 is not supported. Watching works everywhere.

You can share with one friend or one group at a time, and watch while you share.

## Remote access

Use the PC of a friend as if you were sitting at it, to fix something or to play a game that only that PC has. It works between Linux and Windows in both directions, also on Wayland.

<p align="center"><img src="docs/images/remote.png" width="820" alt="The Windows 11 of Ana, with the sound settings open, in the Elo window of a friend on Linux"></p>

1. Open the chat and click the screen with the arrow, or right click the friend and choose **Ask for remote access**.
2. Your friend clicks **Accept** and marks what you may use: the **mouse**, the **keyboard**, the **controller**, or all three.
3. That PC opens in the window of the chat, with its sound.

<p align="center">
  <img src="docs/images/remote-accept.png" width="330" alt="What may Bob use? The mouse and the keyboard are marked. Below there are three switches: You come first, Also as administrator, which Bob asked for, and Sound of this PC">
  &nbsp;&nbsp;
  <img src="docs/images/remote-trust.png" width="355" alt="Tab Remote access in the properties of a friend, with the switch Let Bob in without asking and the mouse and the keyboard marked">
</p>

**Without asking.** To let a friend in at any time, open **Properties → Remote access** and turn on **Let Bob in without asking**. You mark there what that person may use. It works while your PC is on, with you signed in and the screen unlocked. It is off from the start, and only for somebody you would leave alone at your PC.

**As administrator, on Windows.** Windows keeps its questions for a permission, and the programs that run as administrator, away from a friend who uses the PC. To get to them too, choose **Ask for access as administrator**. In the dialog of your friend **Also as administrator** is marked then. After **Let in** Windows asks your friend once, about `elod.exe`, and from the start you can click **Yes** when Windows asks something, and use those programs. Your friend can also give it or take it back with **Change**, or allow it at any time in **Properties → Remote access**. An administrator can do everything on that PC, so this is only for somebody you trust with all of it. The lock screen, its password and `Ctrl+Alt+Del` stay with whoever sits there.

**While a friend uses your PC**, the icon near the clock and the chat say so. **Change** gives or takes the mouse, the keyboard and the controller without stopping, **Stop** ends it, and so does **End the remote access** in the menu of the icon. On Windows and X11 a sign stays over everything too, and your friend sees it in the picture. The arrow in it hides it for both, and the red dot at the edge brings it back. When your friend clicks **Stop** there, Elo asks first. When you do, it ends at once.

**You come first.** When you touch your mouse, your keyboard or a controller, your friend lets go of everything and waits. Their mouse and keyboard work again after you were still for 3 seconds. A controller of your friend does not wait, so that two people can play together. To use the mouse and the keyboard both at once, turn off **You come first** in **Change**.

**`Ctrl+F3` throws your friend out**, at once and from any window. Press it at your own PC. A friend who comes in without asking also has to ask the next time. On some notebooks it is `Ctrl+Fn+F3`. On KDE Plasma the same keys also go to your desktop 3, if you have that many.

| Keys, while you use the PC of a friend | What they do |
|---|---|
| All of them | Go to the PC of your friend, also `Alt+Tab` and the system key |
| `Ctrl+Alt+Shift+Z` | Give the mouse and the keyboard back to you. A click on the picture goes in again |
| `Ctrl+Alt+Shift+F` | Whole screen, and back |
| `Ctrl+Alt+Shift` and `←`, `→` or a number | Another screen of that PC |
| `Ctrl+Alt+Shift+M` | Game mouse, for games that turn the camera with it. Elo turns it on by itself when a game hides the pointer |
| `Ctrl+Alt+Shift+Q` | Leave that PC |

- **Controllers**: up to 4, from Xbox, PlayStation or another brand that your system knows, with vibration. On the PC of your friend each one is an Xbox 360 controller. Linux may need a permission once, and Elo has a button for it. Windows needs the free driver [ViGEmBus](https://github.com/nefarius/ViGEmBus). Elo offers to install it from the page of its author, after checking the file.
- **Fast**: the pointer moves at once, because your own PC draws it. On a screen of 60 Hz, what a movement or a click changes was back in the picture after about 20 ms, plus the ping between you. The bar at the top has 720p, 1080p or native, and up to 120 frames per second.
- **Several screens**: when that PC has more than one, each one is a number at the top of the picture, also in full screen. One click changes to it. If a screen is turned off meanwhile, the numbers follow and you stay on the one you chose. Only GNOME asks your friend again when that happens.
- **Linux**: tested on KDE Plasma, GNOME, Hyprland, Sway and labwc. KDE and GNOME ask your friend once, in a window of their own, and then remember it. In that of GNOME, **Allow Remote Interaction** has to be on, and each screen that you may see has to be marked. To mark others later, your friend clicks **Choose again** after **Accept**. To use the PC of a friend any desktop works, also X11.
- **Windows**: without the administrator access, Windows keeps its questions for a permission and the programs that run as administrator out of reach. The picture stands still while it asks, and Elo tells you why. The lock screen is always out of reach.

## Groups

Every network is also a group. The balloon beside its name opens a chat for all, and the phone starts a call.

<p align="center"><img src="docs/images/group.png" width="820" alt="A group with the screens of two friends, one large and one small, the call below them, the chat beside them and the arrow between"></p>

- **Chat**: whoever is online gets the message straight from your PC. If somebody did not get it, the message says so. As in the other chats, no message is written to the disk.
- **Files** and screenshots can be sent with the clip, by dropping them on the window or by pasting them. Each person online chooses whether to accept, unless they turned on [automatic downloads](#chat-and-files). You see how many already have it, and can take the offer back. It stays while your Elo is open, up to 30 minutes after you close its windows. Pictures and videos show up as in the other chats.
- **Call**: it rings for who is online, and each one joins or declines. Who declined, or came online later, can still join. Up to 8 people. A green ring shows who speaks. Nobody owns the call: it goes on when the one who started it leaves.
- **Screens**: several people can show theirs at the same time, in a call or not. Each one goes only to those who click **Watch** on it, up to 8. They open in the window of the group, next to the chat. Click one to make it large and click it again to see all of them. Each has its own volume.
- **One screen at a time**: the arrow at the edge of the chat leaves only the large one in the window, without the chat and the others. Click it again and everything comes back. The button **Only this screen**, on the picture, puts away just the other screens. One that is out of sight is silent, and uses no Internet.
- **Upload**: there is no server in the middle, so your PC sends a copy to each person, also of a file. A voice takes about 24 kbit/s each. A screen in 1080p at 30 frames per second takes up to 10 Mbit/s for each one who watches. With **Balanced** it is up to 5 for each one and 10 in all, which more people share. It is compressed only once. A friend with a slow connection gets a lighter picture, up to 720p, and the others keep the full one.
- **Security**: messages, voices and screens travel in the encrypted tunnel of each pair, and count only when they come from a PC in the signed member list. A removed member is out of the call at once.
- Two members that cannot connect to each other do not hear each other either, unless [a friend is their relay](#help-from-a-friend). What the relay carries it cannot read or hear.

<p align="center"><img src="docs/images/focus.png" width="620" alt="The same group after a click on the arrow: only the large screen, with a line that says 1 more screen"></p>

## The tray icon

| Sign | Meaning |
|---|---|
| Faded rings | Elo is disconnected |
| Green dot | Elo is connected. The text over the icon says how many friends are online |
| Green phone | You are in a call, with one friend or with a group |
| Red dot | You are sharing your screen, with a friend who accepted it or with a group, or a friend is [using your PC](#remote-access) |

## Sounds and notices

Elo plays a short sound when a message, a file or a screen arrives and that chat is not in front of you, one while you call, and one when somebody calls you. Two more tell that somebody joined the group call you are in, and that a friend came online. They come from recordings of real instruments, among them a kalimba, hand chimes and a marimba.

<p align="center"><img src="docs/images/alerts.png" width="330" alt="Alerts tab of the settings with a switch for each notice and sound"></p>

**Settings → Alerts** has a switch for each one, and for the notices that come with them. To hear nothing of one network, right click it and choose **Turn off notices**: messages, calls, shared screens and friends who come online there stay silent, and the window still counts what you did not read. What a friend writes only to you still comes. Friends who were already online when you connected are not announced, and neither is one whose connection only dropped for a moment.

## Plugins

On supported Linux systems, open **Settings → Plugins** to read the warning. **Decline** returns to settings without contacting the plugin sites. **Accept** loads the signed tab and its catalog from GitHub or GitLab. Elo remembers your choice on this PC and checks the catalog only when you open the tab.

No plugins come with Elo. Only turning one on downloads it. Each entry tells you what the plugin can access. A plugin that requests network access needs a second confirmation. Be careful with microphone access combined with network access, as the plugin could send your audio elsewhere.

**Let plugins talk to friends** is off by default. Plugins made for this can then exchange data with the same plugin on your friends' PCs, inside the tunnel. Both of you need the same plugin and this option on. While it is on, Elo tells your connected friends which of these plugins you have on. Turning it off ends the plugins and their connections. After you start the PC, these plugins begin when the Elo window opens for the first time.

**Developer mode** is off by default. After accepting the warning, enable this mode and choose **Add file…** to import a local `.eloplugin`. These files can run code. Elo cannot verify who made them. Only import files from a trusted source. Each import starts disabled, including replacements. Turning developer mode off stops local plugins during a call and leaves catalog plugins alone.

**Remove all** deletes the plugins and their settings and restores the warning. If nothing is installed, choose **Opt out**. Both work offline. You can use all of Elo's built-in connection methods without opening this tab.

See [the plugin guide](https://github.com/Kxinha/Elo-VPN/blob/main/plugins/README.md) to contribute a plugin.

## How it works

```mermaid
flowchart LR
  subgraph A[Your PC]
    G1[Game or program] --> V1[elo0<br>virtual network]
    V1 --> W1[elowg0<br>WireGuard]
    S1[elod<br>finds the path]
  end
  subgraph B[PC of your friend]
    W2[elowg0<br>WireGuard] --> V2[elo0<br>virtual network]
    V2 --> G2[Game or program]
    S2[elod<br>finds the path]
  end
  W1 <== encrypted, direct ==> W2
  S1 <-. signed probes .-> S2
```

### On Linux

The diagram above shows the Linux interfaces.

| Part | What it does |
|---|---|
| `elod` | Service in C. Creates the network, finds a path to each friend, and then sleeps. It runs as a user of its own, never as root, with only two network capabilities. It starts with the app and ends with it. |
| Linux kernel | Carries all the traffic. WireGuard encrypts it, and VXLAN on top gives you a network with broadcasts, so games find matches of friends by themselves. |
| `elo` | Tray icon in C, without libraries. |
| `elo-window` | Qt 6 window. It stays alive during calls, file transfers and while sharing the screen, even when hidden. |
| `elo-media` | Opens the pictures, videos and sound of the chat, with FFmpeg and dav1d inside. It runs only while something is open. |

Since the kernel does the heavy work, the service has nothing to do once friends are connected. In the lab it used about 150 KB of memory of its own and no measurable CPU with 1.6 Gbit/s passing through the network, the tray icon used 64 KB, and Elo added about 0.1 ms of delay.

A shared screen goes through TCP, which slows down for each lost packet. For that connection, and no other, Elo chooses BBR, which goes by how fast the answers come. The service asks the kernel for it when it starts (`tcp_bbr`). Where the kernel has none, TCP works as usual.

### On Windows

On Windows, `elod.exe` runs WireGuard and VXLAN in user space so it can use the same UDP port for path discovery and encrypted traffic. Windows and Linux PCs can join the same network, find games, chat and transfer files.

| Part | What it does |
|---|---|
| `elod.exe` | Service. Creates the network, finds a path to each friend, encrypts and decrypts the traffic. Windows starts it with the app, and it ends with it |
| `wintun.dll` | The network card, made and signed by the authors of WireGuard. It exists only while Elo is connected |
| `elo.exe` | Icon next to the clock, in C |
| `elo-window.exe` | The same window, with Qt 6 inside. It stays alive during calls, file transfers and while sharing the screen, even when hidden |
| `elo-media.exe` | Opens the pictures, videos and sound of the chat. It runs only while something is open |

In a local test with Windows 10 x64 in a virtual machine and a Linux peer, the tunnel carried 439 Mbit/s to Windows and 342 Mbit/s to Linux. The Windows service used about 13 MB of private memory. These figures depend on the CPU and network.

### What leaves your PC

- **STUN**: your PC asks Google (`stun.l.google.com`) and Cloudflare (`stun.cloudflare.com`, `turn.cloudflare.com`) "from which address do you see me?". They see your IP address and port, which any website also sees. They learn nothing about your networks, codes or friends. Without this question a PC behind a router cannot know its own public port.
- **Updates**: Elo asks GitHub and GitLab for the newest version when the window opens, once a day while it runs, and when a friend shows up with a newer one. This cannot be turned off, because [an old version does not connect](#updates).
- **Plugins** contact GitHub or GitLab only with your permission. The site sees your IP address. Plugins with network permission can make their own connections. If you let plugins talk to friends, those friends learn which of these plugins you have on.
- **Your router** is asked to open a port for Elo, and to close it when Elo disconnects. That request does not leave your home. You can turn it off in **Settings → P2P → Open a port in the router**, where you also see what the router answered.
- **Everything else goes only to your friends.** It goes straight to each one, or, encrypted, through a friend who accepted to be a relay.

## Connection methods

Most homes sit behind a router, and many behind a second one at the provider (CGNAT). Those let traffic out, but refuse what comes in uninvited. The way around it is to have both sides call at the same time: each router sees an outgoing call and lets the answer in.

`elod` tries the methods below by itself, the best one first. When nobody answers in 1 to 2 seconds, the next one joins in, and the ones before keep trying. The first that answers becomes the path.

| # | Method | When it helps |
|---|---|---|
| 1 | Local network | Both PCs are in the same house |
| 2 | Local network, through the router | Both PCs are in the same house and cannot see each other: a Wi-Fi that isolates its devices, or a virtual machine on macvtap and its host |
| 3 | Direct IPv6 | Both have IPv6. There is no address translation to get around |
| 4 | IPv6 through UDP port 500 | Routers that block IPv6 calls but let IKE through |
| 5 | Port opened by the router (PCP, NAT-PMP, UPnP), or by you | The router accepts requests to open a port, or you opened the UDP port of Elo in it by hand |
| 6 | UDP hole punching, IPv4 | The usual case, also behind CGNAT |
| 7 | Port prediction | A router that changes ports in a regular order |
| 8 | 256 ports against guesses | One of the two routers uses a random port for every connection, or gave a PC another port since the last time |
| 9 | TCP hole punching | UDP is blocked in one of the networks |

**Properties** of a friend has the line **Internet**, with what Elo knows about that network. The question mark beside it compares it with yours and says what that changes between you two:

| Term | What it means |
|---|---|
| IPv4 and IPv6 | The PC has its own IPv6 address on the Internet, without address translation (NAT) |
| no IPv6 | It has none. Usually the provider does not offer it, or it is off in the router or in the PC. The address that begins with `fd66` only exists inside Elo |
| easy NAT | Two servers on the Internet saw the PC on the same port, so a friend knows which one to call. It also appears without NAT, or when only one server answered |
| hard NAT | Each server saw a different port, so the right one has to be guessed. Common on mobile Internet, CGNAT and company networks |
| UDP blocked | No server answered over UDP, which nearly every direct method uses |

The probes leave from the very port that WireGuard uses, so the opening they make in the router is the one that the traffic needs. In the lab a usual connection takes less than a second, TCP takes 1 to 4 seconds, and the many ports method about 5 to 30 seconds.

**Through the router (2)** needs IPv4, and a router that hands the packets back. Some guest networks refuse that on purpose, and then the next method gets its turn. On Linux only the packets of Elo take that way, and on Windows it is a route to that one address, made only when it does not answer directly. Both disappear when they are no longer needed.

There is no method that uses a server of somebody else. When both networks refuse all of these, only a friend who accepted to be a relay can help.

### Help from a friend

A third member who is connected to both can help in two ways. They are two separate options in **Settings → P2P**, and the question mark beside each one explains it.

**Help friends connect** is on from the start. Your PC is a meeting point: it tells one friend that the other is looking for it, with the newest address of each, and both try at the same moment. Then they connect **directly** and your PC is out of it. It costs a few small messages. It helps most when an address has just changed, or when one of the routers uses random ports. In the lab two friends found each other again in 6 seconds after a new IPv6 address, and in 14 seconds without a meeting point.

**Use my connection as a relay** is off until you turn it on and accept the warning. When two friends cannot connect directly, what they send to each other passes through **your Internet**.

- **It is the very last resort.** Every direct method gets its time first, which takes about 20 to 35 seconds. When a relay in use drops, Elo comes back to it sooner, after a short new try. Elo keeps looking for a direct path while the relay works, and changes over by itself.
- **It uses your download and upload.** You can set a limit, which the traffic of your friends can use almost whole and never passes, and the settings show how many friends are using it.
- **You cannot read what passes.** WireGuard encrypts it on one end and only the other end has the key. Your PC sees who talks to whom, when and how much.
- **There is only one relay on the way**, and it opens nothing on your PC or in your home network.
- **Nobody is a relay without accepting.** It is off until the person turns it on, and a PC where it is off carries nothing, whatever the others ask of it.

A friend reached over a relay has a yellow dot in the list. **Properties** says through whose Internet it goes, why there is no direct connection and what would open one, and whether that friend accepted to be a relay. The delay is the sum of both ways. In the lab, where the PC in the middle has no limit of Internet, a relay carried 700 Mbit/s or more.

<p align="center"><img src="docs/images/relay.png" width="330" alt="Properties of a friend over a relay: through whose Internet, and the reason, that no direct method worked and no port answered"></p>

## Invitations

```mermaid
sequenceDiagram
  participant O as Owner
  participant N as New member
  participant M as Other members
  N->>O: Code of this Elo (chat)
  O->>N: Invitation that only that code opens (chat)
  N-->>O: Request to get in (straight to the PC, if it gets there)
  N->>O: Otherwise the reply code, encrypted (chat)
  Note over O: Sees the name and the photo, accepts,<br>and signs the new member list
  O->>M: New member list and addresses (inside the tunnels)
  alt Direct connection
    O-->>N: Signed member list over the tunnel
  else Still waiting, no helper available
    O->>O: Check the public UDP port again
    O->>N: Encrypted confirmation with signed list and owner addresses (chat)
    N->>N: Verify the list and finish joining
    N-->>O: Retry direct connection
    O-->>N: Retry direct connection
  else Still waiting, helper available
    O->>N: Encrypted confirmation with signed list and helper addresses (chat)
    N->>M: Connect to a willing member
    opt Relay enabled and needed
      M-->>O: Carry packets between the two computers
    end
  end
```

All codes are text that starts with `elo-`, with a checksum that catches copying mistakes. **None of them can be read by somebody who only finds it**, in a picture, in a chat or by asking an AI.

**The code of the new member is a key and nothing else.** Elo makes a new one each time it opens and never writes it to the disk. It has no name and no address in it.

**The invitation is encrypted for that code.** Inside are the name and public key of the network, the name, public key and addresses of the owner, and a 128 bit secret that belongs only to this invitation. Only the Elo that showed the code can open it.

**The reply is encrypted** with a key made from that secret. Only the owner can read the address of the new member.

**The confirmation code** delivers the signed member list after acceptance. Only the intended PC with a pending request for that network can use it. The code expires after 15 minutes. When helpers are available, it includes the addresses of up to three of them, using the existing bridge code format. Carrying traffic still requires a separate opt-in.

With no helper, the owner queries the configured IPv4 STUN servers again, allowing up to half a second for replies. If none arrive, Elo keeps the last known addresses. The encrypted code carries the owner's contact card, including addresses, ports and NAT information, and three results from the owner's search. They say whether Elo tried the public or mapped UDP port, tried TCP, and received any direct probe reply.

Copying the code starts two minutes of frequent retries on the owner's PC. Pasting it does the same on the new PC. If UDP went unanswered or TCP was already tried, both can retry TCP on the next shared four-second interval while UDP continues. Restrictive routers can still prevent a direct connection.

**An invitation alone lets nobody in.** The owner always decides, by pressing **Accept**. Before that the new member has no tunnel to the PC of the owner: only the request and the photo pass, encrypted with the same key.

The chat still matters. Whoever can change your messages on the way could put another code in place of the one of your friend, so look at who is asking before you accept.

**To cancel invitations**, right click the network and choose **Cancel sent invitations**. Removing a member does the same by itself.

**The member list is signed by the owner.** Members pass it to each other, but nobody else can change it. Every list has a number, and an older one never replaces a newer one.

**The name and the addresses of a PC are signed by that PC.** Friends pass them to each other too, so that you find somebody whose address changed. Nobody can give another friend a name or an address: what the friend did not sign does not count.

**The codes only work between two copies of the same Elo.** One from another version says so when you paste it.

A network can have up to 255 members, and each PC can be in up to 64 networks, with 512 friends in all. Members of one network do not see those of another.

## Encryption

| What | How |
|---|---|
| Traffic between PCs | WireGuard: ChaCha20-Poly1305, with new session keys about every 2 minutes |
| Agreement on the keys | Curve25519, in the Noise IK handshake of WireGuard. The private key is created on your PC and never leaves it |
| Probes that look for a path | 128 bit keyed BLAKE2b, with a key that only the two PCs can compute |
| [Which Elo it is](#the-same-elo-on-both-sides) | A pass of 256 bits that only the packages of that version have. It goes into the probes, into the second key of WireGuard (its preshared key) and into the codes, and is never sent |
| Invitation | XChaCha20-Poly1305, with a key agreed by Curve25519 between the code of the new member and a key made for that invitation |
| Request, photo before the yes, and reply code | XChaCha20-Poly1305, with a key from the invitation |
| Member list | EdDSA signature (Curve25519, BLAKE2b) of the owner |
| Name and addresses of a PC | EdDSA signature of that PC, with its own key (as in XEdDSA) |
| Voice calls | Opus audio inside the direct WireGuard tunnel |
| Shared screens | Video and sound over TCP inside the same tunnel. The friend who watches opens one port, only for you, and expects a random 128 bit password sent through the tunnel |
| Messages and files | The WireGuard tunnel above, nothing else in between. For each file the receiver opens one port, only for that friend, and expects a random 128 bit password sent through the tunnel |
| Releases | Ed25519 signature, checked by the app before it installs |

On Linux the traffic uses the WireGuard of the kernel, unchanged. On Windows it uses the same protocol, written for Elo in [`src/wg.c`](src/wg.c) and tested against the one of the kernel. That code and all the other parts use [Monocypher](https://monocypher.org) 4.0.3, included in `vendor/`. Elo invents no cryptography, but the way it puts these parts together, and its WireGuard for Windows, are new code that **has not been audited by third parties**.

Your virtual addresses (IPv4 and IPv6) and hardware address are computed from your public key, so a member cannot take the address of another one. Elo also checks each packet that comes out of a tunnel: it counts only with the address of the friend that this tunnel belongs to.

### The same Elo on both sides

A friend is a person that you know, and also a program on your network. That program decides what it asks of your PC, so you should be able to count on it being the one that you know too.

Elo is free software, and anybody may change it. But a copy that was changed does not get into a network of the official one, and neither does an old version:

- **Each version has a pass**, 32 random bytes that exist only in the packages of this project and never in this repository. Two PCs connect only with the same one. It is in the first packet that they exchange and in the keys of WireGuard, so without it there is no tunnel, nor any answer.
- **The next version has another pass.** Who takes one out of a package has to do it again each time.
- **What you build from the source has no pass**, and connects with others who did the same. See [Build and test](#build-and-test).

This keeps apart who does not go out of the way to get in. It is no proof: somebody skilled can take the pass out of a package, as with any program that runs on the PC of somebody else. So invite people that you know, keep **Protect this PC** on, and remove who breaks your trust: the owner of a network can do that at any time, and it does not depend on the program that the person uses.

## Protection of your PC

A friend is not a stranger, but the PC of a friend can be infected. With **Protect this PC** on, which is the default:

- friends reach only the ports that you allow, for TCP, UDP or both;
- answers to connections that you started, `ping`, the chat, and the search for games still work. That search never reaches services of the system, like remote desktop;
- nothing passes through your PC to your home network. From one friend to another only [the relay](#help-from-a-friend) does, encrypted, and only if you accepted to be one.

The rules are the same for IPv4 and IPv6. Messages that announce IPv6 routers or neighbours are always dropped, also with the protection off, so the PC of a friend cannot pose as your router.

Allow the port of a game only on the PC that hosts it. For example, `25565` for Minecraft Java.

[Remote access](#remote-access) starts only with your **Accept**, or for a friend that you let in without asking. Your PC decides what counts: a key from somebody who may only use the mouse is thrown away there, whatever the other side says. The power and sleep keys never pass. Whoever sits at your PC [comes first](#remote-access), and `Ctrl+F3` throws the friend out. The permission is tied to the key of that friend, not to the name, and goes away when you leave the last network you have together. One friend at a time can use your PC.

A friend gets to what belongs to the administrator of your Windows only after Windows asked you. The service of Elo takes that yes only from a program that runs as administrator itself, so no ordinary program can say it for you. Meanwhile a small helper, `elod hands`, shows the question of Windows to your friend and presses the keys there. It speaks only with the window of Elo, cannot start another program, and ends with the access. It leaves the lock screen and its password alone.

On Linux, Wayland does not tell Elo that you touched your mouse or your keyboard. So a small service does, `elo-owner`, and only while a friend uses your PC. It runs as a user of its own, reads only the mouse and the keyboard, and has no network and no files. All that it tells the window is that something was touched, never which key.

A picture or a video can be made to attack the program that opens it. So the window never opens one. `elo-media` does, with the file already open and nothing else: before it reads the first byte it gives up everything but memory and time. On Linux a seccomp filter refuses every other call to the system, so it cannot open a file, use the network or start a program. On Windows it runs in an AppContainer without any permission, at low integrity, and cannot start other programs. When it falls or does not answer, the window goes on and the file stays a file.

Each [plugin](#plugins) runs in a separate process. Elo verifies the signed catalog and checks every download against it. Developer mode also accepts unsigned local files. Their checksums detect corruption but do not establish trust. The Linux client requires Landlock ABI 3 or later and seccomp to restrict file access and network use. A plugin that talks to friends has no connection of its own. The window carries its data through the tunnel, over a port that only that friend can call and a one-time token. The tab is hidden on other systems.

If the system uses firewalld or ufw, Elo opens only what it needs while it is open, and undoes it when you quit.

**On Windows** the rules are the same, and Elo checks them before Windows sees a packet. Shared folders, remote desktop and everything else stay closed to friends until you allow the port. Windows Firewall stays on. While connected, Elo adds temporary rules for its virtual adapter and service. The installer also adds a TCP rule for files and shared screens to `elo-window.exe` on local Elo addresses (`10.66.0.0/16`). Uninstalling removes that rule.

Only the person logged in at the PC, and root or an administrator, can give orders to the service. When two people are logged in at the same PC, both see the same Elo, with its chats.

## Updates

<p align="center"><img src="docs/images/update.png" width="330" alt="The update page: the new version, what changed, the button to update and the link of the project"></p>

**Everybody has the same version, or there is no connection.** So an update is not optional. When a new version comes out, the window of Elo shows what changed, a button to update and the link of this page, and nothing else until it is done.

- **If friends are connected at that moment**, your network stays open for 15 minutes, so that nobody falls out in the middle of a game. The page says how long is left. Without friends it closes at once.
- **If only the tray icon is open**, it tells you, and the window comes by itself when the network closes.
- **Until a friend updates**, the list says that this friend has an old Elo. Networks, friends, addresses, keys and allowed ports stay, and you find each other again by yourselves when both have the new version.

Select **Update now** and approve the system prompt. Elo downloads the package, installs it and reopens. This clears the chat history, which is only in memory. On Linux systems that use rpm-ostree, restart the PC to use the new version.

Every update has a list of its files signed with a key that is only on the maintainer's computer. The public half is built into Elo. If somebody breaks into GitHub or GitLab and publishes a changed package, Elo refuses it. The check happens in the window, in the service before it closes the network, and again as root or administrator right before the installation, which also refuses versions that are not newer.

Elo asks GitHub and GitLab at the same time when you open the window, once a day while it runs, and when a friend shows up with a newer version. One of the two sites is enough. When neither answers nothing closes, and the word of a friend alone never closes your network either. To ask right now, open **Settings → About → Check now**.

For manual verification, download [SHA256SUMS](https://raw.githubusercontent.com/Kxinha/Elo-VPN/updates/v0.29.1/SHA256SUMS) and [SHA256SUMS.sig](https://raw.githubusercontent.com/Kxinha/Elo-VPN/updates/v0.29.1/SHA256SUMS.sig) beside the package and run these commands on Linux.

```sh
printf -- '-----BEGIN PUBLIC KEY-----\nMCowBQYDK2VwAyEACCNkvNoRlGDDMkC3THKO9n6DkgBsJ7RmFPY1xqDcV5M=\n-----END PUBLIC KEY-----\n' > elo.pem
openssl pkeyutl -verify -pubin -inkey elo.pem -rawin -in SHA256SUMS -sigfile SHA256SUMS.sig
sha256sum --ignore-missing -c SHA256SUMS
```

On Windows, `Get-FileHash` in PowerShell shows the SHA256 of the installer, to compare with its line in `SHA256SUMS`. When Elo updates itself, it also checks the signature.

## Limits

- **Some pairs of networks cannot connect directly.** If both routers use a random port for every connection and there is no IPv6 on both sides, no direct method works. [A friend who accepts can carry the traffic](#help-from-a-friend). Turning on IPv6 in both routers, or a public IP address on one side, solves it without help.
- **A relay is a member with a direct path to both PCs who accepted to lend the Internet.** Without one, two PCs that cannot connect directly stay disconnected.
- **Friends can find out your IP address.** The window does not show it, but a direct connection always tells it to the other PC, and the Elo of your friend finds it in the invitation. Use Elo with people you know.
- **It is not a VPN to hide on the Internet.** Your browsing keeps going out through your own provider.
- **On Windows** there is no version for ARM processors, nor for anything older than Windows 10 version 1809.
- **Sharing the screen** needs Windows 10 version 1903 or newer, or Wayland on Linux. On Windows 10 before version 2004, and on Linux with PulseAudio instead of PipeWire, the shared sound includes your call.
- **Remote access** to a Linux PC needs Wayland. X11, which Cinnamon and XFCE use, can only be on the side of who controls. A desktop that lets no program move the mouse only shows its screen, and Elo says so. GNOME ends it when the screen locks. On labwc `Alt+Tab` stays on your PC, and the menu **Press there** sends it. Keys go by their place, so with different keyboard layouts the letters are those of the PC of your friend.
- **After a change of address**, such as switching Wi-Fi networks, some routers can take a few minutes to let friends reconnect. Keep Elo open while it retries. You usually keep the same virtual addresses. On Linux, a new temporary IPv6 address, which many homes get every day, does not interrupt anything: the connection stays on the old one, which is still valid. On Windows that is only so for the friends reached over another address.
- **When your router starts again** and gives you another address on the Internet, one friend who is still connected to you is enough: Elo notices the change in half a minute at most, that friend tells the others, and everybody is back. In the lab it took about 20 seconds. When only the port changed, as when a friend closes Elo and opens it again, two people find each other alone, in 5 to 20 seconds in the lab. After hours away it usually takes less than a minute, and sometimes a few.
- **When your address changes and no other friend is connected**, two people cannot find each other: the router of your friend only lets in who it already knows, and Elo asks no server where anybody is. Send your friend a new invitation to the same network. With the UDP port of Elo open in the router of one of you, by UPnP or by hand, it works without that. **Properties** of a connected friend shows that port of your PC as **Local**.
- **If everybody in a network changes address while all are offline**, somebody has to be invited again.

## Command line

`elod` talks to the service that is running. On Windows it is `"C:\Program Files\Elo\elod.exe"`, with the same commands.

| Command | What it does |
|---|---|
| `elod status` | Everything about the network, as JSON |
| `elod on`, `elod off` | Connect, disconnect |
| `elod create NAME` | New network |
| `elod invite NET CODE` | Invitation for the code of a friend. The ids and your own code are in `elod status` |
| `elod confirm NET ID` | Get a confirmation code for an accepted member, with or without helpers |
| `elod finish NET CODE` | Apply the confirmation to a specific pending network |
| `elod paste CODE` | Use an invitation, reply or confirmation code |
| `elod admit NET ID`, `elod refuse NET ID` | Let in who asks, or not |
| `elod ping NAME` | Delay to a friend, by name or address |
| `elod say ADDRESS TEXT` | Send a message to a friend |
| `elod allow 25565` | Allow a port, TCP and UDP |
| `elod allow tcp/80,8000-8010` | Several ports, only TCP |
| `elod deny 25565` | Close it again |
| `elod mute NET 1`, `elod mute NET 0` | No notices of one network, or again |
| `elod router 0`, `elod router 1` | Do not ask the router for an open port, or ask again |
| `elod meet 1`, `elod meet 0` | [Help friends connect](#help-from-a-friend) directly, or stop |
| `elod relay 1`, `elod relay 0` | [Lend your Internet](#help-from-a-friend) to friends who cannot connect directly, or stop |
| `elod relay_max 10` | Lend at most 10 Mbit/s, or `0` for no limit |
| `elod trust ID 3` | Let a friend [use this PC](#remote-access) without asking. Add 1 for the mouse, 2 for the keyboard and 4 for the controller. `0` turns it off |
| `elod admin on ID`, `elod admin off ID` | On Windows, a friend who comes in without asking is also administrator, or not any more. The first one works only in a terminal that runs as administrator |
| `elod let_go` | End the remote access now |
| `elod out ID` | The same as `Ctrl+F3`: end it, and that friend has to ask the next time |
| `elod --help` | All the others |

## Build and test

You need a C and C++ compiler, `make`, `pkg-config`, `curl`, `sha256sum`, `nasm`, `perl`, `meson`, `ninja`, and the development files of Qt 6 (Widgets and DBus), libopus, libpipewire and zlib. The first build downloads a pinned [miniaudio](https://github.com/mackron/miniaudio) header (MIT No Attribution) for device I/O, the source of [RNNoise](https://github.com/xiph/rnnoise), which takes the noise out of the microphone, and the source of [libvpx](https://www.webmproject.org), the VP9 codec, which becomes part of the window. It also builds the parts of [FFmpeg](https://ffmpeg.org) that read files, and [dav1d](https://code.videolan.org/videolan/dav1d), for `elo-media`. Windows also builds [Opus](https://opus-codec.org/) from a checksum-verified source archive.

```sh
make                 # service, tray icon and window
make LIBC=1          # tray icon linked to the C library, for other architectures
sudo make install
sudo systemctl enable --now elo.socket
```

A copy installed this way does not update itself: when a new version comes out, get the source again and build it. It also has [no pass](#the-same-elo-on-both-sides), so it connects with others who built the same version, and not with the official packages.

**A circle of your own.** With a pass of your own, only who has it connects. Use the same 32 numbers on every PC, and keep them between you:

```sh
make CFLAGS="-DELO_PASS=0x3f,0x91,..."
```

If you publish a changed version, give it a name of its own, so that nobody takes it for this one. The [license](LICENSE) asks you to keep the credit and to publish your source too.

### Build the Windows installer on Linux

Install Podman and run the following from the repository root. The first build compiles a static copy of Qt for each architecture. The [build recipe](packaging/windows/qt.sh) checks the downloads of Qt and Wintun.

```sh
packaging/audio.sh windows
packaging/video.sh fetch
packaging/media.sh fetch
podman build -t elo-build-win packaging/windows
mkdir -p dist
podman run --rm --network none -e SOURCE_DATE_EPOCH="$(git log -1 --format=%ct)" \
  -v "$PWD:/src:ro" -v "$PWD/dist:/out" elo-build-win \
  sh /src/packaging/windows/build.sh /src /out
```

The installer and ZIP appear in `dist/`. To build the full release with Linux packages as well, use `packaging/build.sh` with Podman, bsdtar, dpkg-deb and rpmbuild installed.

### Signed updates

From a clean commit run `packaging/build.sh` and `packaging/sign.sh` with the maintainer key stored outside the repository. The first one makes the pass of the version, keeps it in `~/.config/elo-release/` and puts it only into the programs, not into the source that it packs. In a separate worktree of the `updates` branch, `packaging/stage-update.sh /path/to/worktree` stages files on disk. Review and commit the new version folder together with both manifest files in `latest/`. Push the same commit to both mirrors. Each version keeps its own download URLs.

### Tests

| Test | What it checks |
|---|---|
| `make check` | The connection lab: private networks with routers of several kinds, no root needed. Includes the window, clicked from start to end |
| `tests/winlab.sh` | The same lab with a real Windows, in a virtual machine, as one of the PCs |
| `tests/distros.sh` | Install, use, update and remove in 14 distros |
| `tests/podman.sh` | Two PCs with systemd and firewalld, the window used with a mouse |
| `pkexec sh tests/root.sh build/elod` | The cases that need real root |
| `tests/media.sh` | The pictures, videos and songs of every kind, the player and its sound, and hundreds of damaged files. It needs `ffmpeg` and `bwrap` |
| `tests/plugins.sh` | Consent, mirrors, signed downloads, local imports, isolation and voice calls. `make check` also connects the plugins of three PCs. Requires a repository checkout, `openssl` and `python3` |
| `tests/t_capture.cpp` | What the screen capture of the system brings, picture and sound |
| `tests/t_hands.cpp`, `tests/t_pads.cpp`, `tests/t_pads_win.cpp` | The mouse, the keyboard and the controllers of a real desktop, moved the way a friend does it |
| `tests/t_owner.c` | Whoever sits at a Linux PC, noticed with made up mice and keyboards. In a virtual machine, as root |
| `tests/fuzz.c`, `tests/fuzz_chat.c`, `tests/fuzz_group.c`, `tests/fuzz_join.c`, `tests/fuzz_plug.c` | Damaged and hostile codes and messages |
| `tests/t_online.c` | When a friend who comes online is announced, and when not |
| `tests/t_wg.c` | The WireGuard of the Windows version and its filter of packets |

#### Test the installer in Windows VMs

On a Linux host with KVM, QEMU, MinGW-w64, OpenSSH and the Linux network lab dependencies, place the Windows images under `WINVMS`. The lab expects these folders.

| Test argument | Folder under `WINVMS` |
|---|---|
| `win10-32` | `win10-32` |
| `win10` | `win10-64` |
| `win11` | `win11-ia` |

Each folder needs a powered-off `base.qcow2` and an SSH key at `ssh/id_ed25519` for a test administrator named `ia`. Use PowerShell as the SSH shell. Windows 11 also needs `OVMF_VARS.fd`. The lab writes to a disposable disk overlay and uses an isolated network. Use test images without personal data.

```sh
make build/elod build/elod-user
for arch in i686 x86_64; do
    mkdir -p "build/win/$arch"
    "$arch-w64-mingw32-gcc" -O2 -s -static -o "build/win/$arch/wintool.exe" tests/wintool.c -lws2_32
done
export WINVMS=/path/to/Windows
export WINSETUP="$PWD/dist/elo-vpn-0.29.1-windows-setup.exe"
mkdir -p build/friend # the Linux PC needs the Elo of the same release
bsdtar -xOf dist/elo-vpn-0.29.1-1-x86_64.pkg.tar.zst usr/bin/elod >build/friend/elod && chmod +x build/friend/elod
export WINFRIEND="$PWD/build/friend/elod"
tests/winlab.sh win11 build easy ipv6 chat photo voice games protect inside6 back
```

Replace `win11` with either Windows 10 test argument to test the same installer there. To check the desktop window and tray icon, enable automatic sign-in for the test account in the guest and add `desk` as the last test.

Found a problem? Open an issue on [GitHub](https://github.com/Kxinha/Elo-VPN/issues) or [GitLab](https://gitlab.com/kxinha/Elo-VPN/-/issues).

## License

[GPL-3.0-or-later](LICENSE). Copyright (C) 2026 Kxinha.

You can use, change and share this project. If you share it, changed or not, the source code has to stay open under the same license, and the credit to Kxinha with the link to this repository has to stay. That credit is an additional term under section 7(b) of the GPL, written at the end of [LICENSE](LICENSE).

Monocypher has its [own license](vendor/LICENCE.md) (BSD 2 clause or CC0). The window contains libvpx, libyuv and RNNoise (BSD 3 clause). `elo-media` contains FFmpeg (LGPL 2.1 or later, without any part under the GPL) and dav1d (BSD 2 clause), both built from the unchanged source by [`packaging/media.sh`](packaging/media.sh). The video in the picture of the chat is the trailer of [Sintel](https://durian.blender.org), © Blender Foundation, [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/). The version for Windows also contains Qt (LGPL 3), Opus and Wintun; their terms are in `licenses.txt`, next to the program. The sounds are made from the [Versilian Community Sample Library](https://github.com/sgossner/VCSL) (CC0).
