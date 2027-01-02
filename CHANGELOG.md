# Changelog

## 0.29.1

- Elo now asks you to confirm before turning on Auto-download files. The warning explains that new files from private chats and groups will download without asking first. This setting stays off by default.

## 0.29.0

- You can now turn on Auto-download files in Settings → Network. Elo then saves new files from private chats and groups without asking, even when only the tray icon is open.
- This is off by default. Choose the folder in Settings → General. If a file with the same name is already there, Elo keeps both.

## 0.28.1

- Turn off on this PC is gone from the menu of a network, and so is the command elod pause. If you had turned a network off, it is on again after this update, with the same friends and without a new invitation.
- Fixed: in remote access, when the PC of your friend did not change to the screen that you asked for, the number of that screen could stay marked.

## 0.28.0

- This update is required, for you and for your friends. From now on two PCs only connect when both have the same official version. Until a friend updates, you see each other as offline. Networks, friends, addresses and allowed ports stay as they are.
- When a new version comes out, Elo shows what changed, with a button to update and the link of the project, and nothing else until it is done. If friends are connected, your network stays open for 15 more minutes, so that nobody falls out in the middle of a game.
- Copies of Elo that somebody changed no longer connect to the official one. A friend is also a program on your network, and now you know that it is the one of the project. The list tells you when a friend has an old Elo, or one that was changed.
- Each PC now signs its name and its addresses. Before, a member with a changed Elo could give another friend a wrong name or address in your list.
- Fixed on Linux: a member with a changed Elo could send you packets with the address of another friend, or of a PC in your home. Now each packet counts only with the address of the friend who sent it.
- Invitations and codes of older versions no longer work, so send new ones. Whoever is already in a network does not need any.

## 0.27.0

- Remote access on Windows: you can ask for access as administrator. Your friend accepts, Windows asks them once, and from the start you can click Yes when Windows asks for a permission, and use programs that run as administrator. Before, only somebody at that PC could. Click the screen with the arrow in the chat, or right click the friend.
- Your friend can also give it or take it back while you are connected, with Change, or allow it at any time in the Properties. The lock screen and its password stay with whoever sits at the PC. This needs the update on both PCs.
- The sign that says who is using the PC is now in the picture too, so you no longer click in it without seeing it. If you click Stop there, Elo asks first. The arrow hides the sign, and the red dot at the edge brings it back.
- When Windows asks something, or somebody locks that PC, Elo now says why the picture stands still.
- Fixed: on a small screen, the dialog that lets a friend use your PC could open with its buttons below the edge. The same could happen with invitations.
- If you come from 0.25.1 there is more, see 0.25.2 to 0.26.0: whoever sits at a PC comes before the friend who uses it, Ctrl+F3 throws that friend out, and friends find each other again after a router starts again.

## 0.26.0

- Remote access: whoever sits at the PC comes first. When you touch your mouse, your keyboard or a controller, your friend lets go of everything, and waits until you were still for 3 seconds. Before, the two of you fought for the mouse. Your friend sees why nothing moves.
- Ctrl+F3 at your own PC throws your friend out at once, from any window. A friend who comes in without asking also has to ask the next time.
- A controller of your friend does not wait, so that two people can play together. To use the mouse and the keyboard both at once, turn off You come first, in the dialog that lets your friend in or with Change.
- Both work on Windows 10 and 11, KDE Plasma, GNOME, Hyprland, Sway and labwc. Only the PC that is used needs this version.
- On Linux a small service notices the mouse and the keyboard, because Wayland does not show them to Elo. It runs only while a friend uses the PC, has no network, and never says which key it was.

## 0.25.3

- Fixed: a friend who closed Elo and opened it again could stay away for hours, or for good. Many routers give the PC another port then, and whether Elo found it depended on which of the two had the lower number. Now it does not matter: in our tests it takes 5 to 20 seconds. When your friend comes back many hours later it usually takes less than a minute, and sometimes a few.
- When your router starts again and you get another address on the Internet, Elo notices it in half a minute at most. A friend who is still connected tells the others, and everybody is back without doing anything. In our tests it took about 20 seconds.
- Fixed: after such a change, new invitations could still have the old address in them.
- An invitation to a network where your friend already is now brings your new address. Your friend does not have to leave the network, and in most cases nobody has to send a reply code back.
- Fixed: with many ports open at the same time, one side could say Connected while the other went on looking for more than a minute.
- If you open the UDP port of Elo by hand in your router, your friends now use it, and find you from any address.
- With several friends away, Elo looks for all of them from the same 256 ports, and guesses less for each one. That is easier on small routers, and on providers that give each home only a few ports.
- For two people alone there is a limit: when the address of one of them changes and no other friend is connected, send an invitation again. Elo does not ask any server where your friends are.
- Both PCs need this version to find a new port.

## 0.25.2

- A shared screen and remote access keep a good picture on a connection that loses packets, such as a poor Wi-Fi. In our test, with one packet in a hundred lost, the picture got about 2 of the 17 Mbit/s that it asked for. Now it gets all of them, and arrives in time.
- Only the PC that shows its screen needs this version, and only on Linux. Most distributions have what it uses, which is called BBR. Without it, and on Windows, all works as before.

## 0.25.1

- Fixed: Elo could stop answering when you opened it again from the menu, the icon or a notice while one of its dialogs was open, such as Settings or the one that lets a friend use your PC. On Linux with Wayland the dialog went away or stayed behind the other programs. Now it comes to the front with its window.
- JumperLuko found this and wrote the correction. Thank you!

## 0.25.0

- Remote access: use the PC of a friend with your mouse, your keyboard and your Xbox or PlayStation controllers. In the chat, click the screen with the arrow. Your friend accepts and marks what you may use.
- It works on Wayland, on KDE Plasma, GNOME, Hyprland, Sway and labwc, and on Windows 10 and 11.
- In the Properties of a friend, the tab Remote access lets that person use your PC at any time without asking. You choose between the mouse, the keyboard and the controller. It is off from the start.
- When that PC has more than one screen, each one is a number at the top of the picture, also in full screen. Click it, or hold Ctrl+Alt+Shift and press an arrow or the number.
- All the keys go to the PC of your friend, also Alt+Tab. Ctrl+Alt+Shift+Z gives the mouse and the keyboard back to you.
- While a friend uses your PC, the icon and the chat say so, and end it with one click.
- Both PCs need this version.
- Fixed: on KDE Plasma 6.8, a virtual screen changed to 1920 x 1080 when it was shared. Now it keeps its size.
- Fixed: on a busy Windows PC, Elo could start without its network and stay that way. Now it makes the network card again by itself.

## 0.24.0

- Voice messages are gone from the chat. Elo is for talking live, and the calls do that. If a friend still on 0.23.0 sends one, it arrives as an ordinary sound file that you accept and play.
- The correction from 0.23.0 stays: a damaged sound or video in the chat does not close the window.

## 0.23.0

- Voice messages, for a friend and for a group. With nothing written, click the microphone, speak and press Enter. Esc throws it away, and you can listen to it before it goes. Up to 5 minutes, about 150 kB for each one. Your friend presses play, and you see when it was heard. Until then you can take it back.
- It can play 1.5 or 2 times as fast with the same voice, and the next one plays by itself. A friend with an older Elo gets an ordinary sound file.
- Plugins can talk to the same plugin on the PCs of your friends, inside the encrypted tunnel. This is off from the start: Elo explains it and asks before turning on Let plugins talk to friends. No plugin in the catalog uses it yet, and it works only on Linux for now.
- Fixed: a damaged sound or video in the chat could close the window.
- JumperLuko wrote these changes. Thank you!

## 0.22.3

- An accepted friend can now finish joining with just two PCs. If the automatic connection stalls, copy a confirmation code and send it to your friend. Elo checks the owner's public UDP port again and both PCs retry. This option needs the update on both PCs. Existing bridge codes still work.

## 0.22.2

- Properties explains the line Internet. Click the question mark to compare your PC with the one of your friend, see what it changes between you two, and read what IPv6, no IPv6, easy NAT, hard NAT and UDP blocked mean.

## 0.22.1

- The dot of a friend is green when the connection is direct, and yellow when it goes through the Internet of another friend.
- Properties says why a connection is not direct. The question mark beside Reason lists the methods that Elo tried, whether a port answered, and what opens a direct path.
- New in the list: Could not connect. It appears after 45 seconds, when your friend has Elo open and no port answered between the two PCs. Before, that friend appeared as Offline. Point at the line to read what helps. Elo keeps trying.
- Fixed: after Disconnect and Connect, friends appeared as Offline while Elo was still trying, and TCP was tried before its turn.
- Fixed: on a network that blocks WireGuard the list said Connecting forever.
- After you accept somebody, the invitation says that it is connecting. It says that your friend is in only when it is true, and offers the bridge code when it takes more than 15 seconds.

## 0.22.0

- Right-click a friend and open Properties to see how Elo connected and which local and remote ports it uses. The details follow the connection when the path changes.
- Click the question mark beside Method to learn how that path works and why the port your friend sees can be different. Public IP addresses stay hidden.
- A relay shows who carries the encrypted traffic. No internal ports appear as a direct connection.

## 0.21.1

- Fixed: a friend with an older Elo could still be used as a relay without having accepted, when one of the two PCs at the ends also had an older version. Elo now refuses that.
- The limit of the relay is there to be used: with 10 Mbit/s set, about half of it was reached before. It is never passed.
- Open a port in the router has its question mark too, with what it does, what it needs and whether it is safe.
- The explanation of the relay also says that Elo comes back to it sooner when it was in use and dropped.

## 0.21.0

- Help friends connect now does only that: your PC tells two friends where to meet, both try at the same moment, and they connect directly. Their games, calls and files no longer pass through your Internet.
- New option, off from the start: Use my connection as a relay. If two friends cannot connect directly, their traffic uses your Internet. Elo shows a warning first and nothing happens until you accept. You can set a limit in Mbit/s.
- **After this update nobody is a relay until they accept.** Two friends who only reached each other through a third one stay disconnected until somebody in the network turns the new option on.
- The relay is the last resort. Every direct way gets its time first, also TCP, which now starts sooner.
- A friend whose address changed is found again faster when both of you are connected to a third one.
- The window says whose Internet a connection is using.
- The settings have a new P2P tab with everything about connecting: the port in the router, help for friends and the relay.

## 0.20.0

- New way to connect: two PCs in the same house that cannot see each other now meet through the router. This is the case of a virtual machine on macvtap and its host, and of a Wi-Fi that isolates its devices. It needs no friend and no bridge code. Both PCs need Elo 0.20.0, and some routers may refuse it.
- Elo tries the ways to connect in order, the best one first: local network, local network through the router, IPv6, IPv4, TCP, and the bridge of a friend at the end. The next one joins in when the ones before do not answer.
- When the friend in the middle of a bridge freezes, Elo notices it in about 20 seconds and looks for another way. It took more than a minute.
- Fixed: a member removed while connected over a bridge sometimes did not hear about it on a busy PC.

## 0.19.1

- A new member can now join through a friend even when the first direct connection to the owner fails. After accepting the request, right-click the new member and choose **Copy bridge code**. The new member pastes it in **Follow the request**. Both ends need Elo 0.19.1. The friend in the middle can keep an older version with bridge support and must be reachable from both PCs.
- A bridge code is encrypted for the accepted PC and expires in 15 minutes. It also works for requests still waiting after an update.
- Fixed a race that could leave a removed member waiting for the last signed list when connected over a bridge.

## 0.19.0

- On supported Linux systems, Settings has a new Plugins tab contributed by JumperLuko. The tab loads its catalog from GitHub or GitLab only after you accept. Each plugin downloads separately when you enable it.
- Developer mode adds support for local `.eloplugin` files, based on JumperLuko's contribution. It is off by default. Imported plugins start disabled and stop when you turn developer mode off.

## 0.18.0

- Voice calls can take the noise of a fan or an air conditioner out of your microphone. Turn on Reduce the noise around me in the audio settings of the call. It is off from the start, and your friends need no new version.
- Choose how much of your connection a shared screen may take: Light, Balanced or Full, before you start or while you share, and set a limit for the upload beside it. Full is the default and works as before. Balanced and Light leave room for games and calls.
- Settings, General says whether your router opened a port for Elo, and why not. You can turn that off.
- The port in the router closes when you disconnect or close Elo. It used to stay open for up to an hour, and for ever in some routers.
- Fixed: Elo said that the router opened a port also when another router, such as the one of the provider, was still in the way.
- Fixed: some routers refused to renew the port, because Elo asked with a new key each time.
- JumperLuko wrote most of these changes. Thank you!

## 0.17.0

- Turn off one network on this PC with a right click, and keep the others. You stay a member, and need no new invitation to turn it on again. The friends you only have there see you offline.
- Leave one network without notices: right click it and choose Turn off notices. Its messages, files, calls, shared screens and friends who come online stay silent, and the window still counts what you did not read.
- Right click a network to move it up or down in the list. The order stays on this PC.
- A new address of your PC, as many homes get each day with IPv6, no longer interrupts the friends who are connected. On Windows that is so for the friends reached over another address, such as IPv4.
- JumperLuko wrote these changes. Thank you!

## 0.16.1

- Windows: when the antivirus stops a new version, Elo says so, and not that the download did not finish. Your Elo goes on working as it was.
- Windows: Elo downloads new versions by itself, without starting curl.exe in the background, which looked suspicious to antivirus programs. It also uses the proxy of Windows now.
- Windows: if the antivirus takes a file away in the middle of an update, the installer notices it and puts the version you had back, whole.

## 0.16.0

- One screen at a time. When several are open, the arrow at the edge of the chat leaves only the one you chose, large, without the chat and the others. Click it again and everything comes back. The button Only this screen, on the picture, puts away just the other screens.
- A screen that you put away is silent. In a group it also stops using the Internet until you bring it back, when the friend who shows it has 0.16.0 too.
- Paste a screenshot or a copied picture into any chat with Ctrl+V, with a friend or in a group. It waits above the text, with an X to take it out, and goes when you press Enter. Files copied in the file manager wait there too.
- Change what you share without stopping: the size, the frames per second, the sound, and also the screen or window itself. Click Change, beside Stop. Who watches has nothing to do, also with an older Elo.
- On Windows you can share a whole screen with the sound of only one program, such as the game.
- Fixed on Windows: the sound of a shared screen was almost silent during a call in Discord, and too low with headphones that work as 7.1 or 5.1.
- Fixed on Windows: SteelSeries Sonar, Voicemeeter and others like them brought the voices of the call into the shared sound. They stay out of it now.
- Fixed: a still screen shared with a group ended when a friend with a slow connection got the lighter picture.

## 0.15.0

- Pictures, GIFs, videos and sound show up inside the chat once you accept them: PNG, JPG, GIF, WebP, AVIF, MP4, MKV, WebM, MOV, AVI, MP3, OGG, FLAC and many more. Click a picture to see it on the whole screen.
- Videos have a player with sound, a time line, volume and full screen. Nothing plays by itself, except the GIFs.
- Nothing is downloaded before you accept it, as always. Until then you see the name and the size.
- Files can go to a whole group, with the clip, by dragging them in or with Ctrl+V. Each friend gets their own question and only who accepts downloads it. You see how many already have it.
- For a slow PC, turn off Show media in the chat in Settings, General. The files then come as files and nothing is opened.
- What comes from a friend is opened by a separate program that cannot read your files, use the network or start anything. A file made to do harm stays locked in there.
- To get files in a group, everybody needs Elo 0.15.0. Between two friends the older versions still work.

## 0.14.0

- Several people can show their screens at the same time in a group. Each one has its own Watch button, so nothing starts by itself and nobody spends upload on who is not watching. Watch up to 8 at once.
- Shared screens open inside the window of the chat, beside the messages, and no longer in a window of their own. Click one to make it large, click twice for the whole screen, and hide the chat when you want more room.
- In a chat with one friend, both of you can show your screens at the same time, side by side in the same window.
- A sound and a notice with the name when somebody joins the group call you are in. The chat of the group writes it down too.
- A sound and a notice when a friend comes online. Who was already online when you connected is not announced, and neither is a friend whose connection only dropped for a moment.
- The settings have a new tab, Alerts, with a switch for each of these and for the sounds of messages and calls.
- Everybody needs Elo 0.14.0 to show their screens at the same time. A friend with an older version sees one of them.

## 0.13.0

- Invitations are encrypted. Your friend sends you the code of their Elo, and the invitation you make with it opens only there. Pasted anywhere else, also in an AI, it shows no IP address, no port and no name.
- The code of each Elo is new every time the app opens, and is never saved.
- The request to get in goes to the owner by itself. The reply code only appears when it does not arrive in 15 seconds.
- The owner sees the name and the photo of who asks before accepting. Pasting a reply code no longer lets anybody in without that.
- Who is already in a network stays connected, and nothing has to be done again. To invite somebody, both PCs need Elo 0.13.0. Invitations and replies made by an older version no longer let anybody into your networks.

## 0.12.2

- The icon in the tray says more: a green dot while Elo is connected, a small green phone while you are in a call, and a red dot while you are sharing your screen. The text that appears over it says the same, and how many friends are online.
- The rings of the icon no longer turn into two filled circles in the panels of GNOME, Cinnamon and others that draw it in their own color.

## 0.12.1

- Help friends connect is now on from the start, also after this update. When two of your friends cannot connect directly, your PC can join them. What passes is encrypted from one to the other, you cannot read it, and it uses your Internet only while they need you. To turn it off, open Settings, Network.
- A question mark beside that option explains why it helps, how Elo works with it, and what it means for your security.

## 0.12.0

- Every network has a group: a chat for all, a voice call for up to 8 people, and a shared screen that up to 8 friends can watch. The balloon and the phone are beside the name of the network. Everybody needs Elo 0.12.0.
- A group call rings for who is online. Each one joins or declines, and can still come in later. It goes on when the one who started it leaves.
- The sound of a shared screen can leave out the talk apps (Discord, Vesktop, Fluxer, Element and others like them), so that nobody there hears their own voice. This is the new default. It needs Windows 10 version 2004, or PipeWire on Linux.
- A shared screen in a group is compressed once. A friend with a slow connection gets a lighter picture, and the others keep the full one.

## 0.11.1

- A friend can now be a bridge. When two networks refuse every direct connection, another member connected to both carries the traffic, encrypted from end to end. Turn on Help friends connect in Settings, Network. It is off until you do, and the three PCs need Elo 0.11.1.
- A direct connection still comes first. Elo keeps looking for one while the bridge works, and changes over by itself.
- Properties of a friend says whether the connection is direct or through whom, which path it takes, and whether that friend helps others connect.
- The public IP address of a friend is no longer shown, not in the window nor in the command line.

## 0.11.0

- Share your screen at 15, 30, 60 or 120 frames per second, in 720p, 1080p or the native size.
- Fast and large pictures use more cores of the processor, so 1080p at 120 frames per second and 4K at 60 fit on a good PC. A slower PC sends fewer frames, without getting late.
- Windows 11 24H2 no longer holds the sharing at 60 frames per second, and Elo keeps its pace behind a game or minimized.
- The picture starts sharper when many frames per second are chosen.
- The dialog to share the screen on Windows fits the screen of a small notebook.

## 0.10.1

- The settings are now in three tabs, General, Network and About. The window is half as tall and fits the screen of a small notebook.
- About shows the version, who makes Elo, and links to GitHub, GitLab, the source code and the page to report a problem.
- A dot on About tells when a new version is available.
- The main window and the chat open shorter on small screens.

## 0.10.0

- Share your screen or a single program with a friend, with sound, on Windows and Linux with Wayland. Open the chat and click the screen beside the phone. Both PCs need Elo 0.10.0.
- The friend decides whether to watch. The picture goes straight to that PC through the encrypted tunnel, and its quality follows the connection.
- The sound of a shared screen leaves your call out, so nobody hears their own voice back.
- Sounds for new messages and for calls, made and received, from recordings of real instruments. Turn them off in Settings.
- A double click on a friend opens the chat. The address is still in the right click menu.
- The dot of a friend who is online is green.
- On Windows, Elo connects again by itself when the system takes its network card away right after the start, as can happen during an update.

## 0.9.0

- Call a friend from chat on Windows or Linux. Both PCs need Elo 0.9.0. Voice goes through the existing encrypted tunnel.
- Close the windows and keep talking from the tray. Open Elo to return to the call. Hang up or quit Elo to end it.
- Choose your microphone and speakers, mute either side, adjust volume or hold to talk. Headphones are recommended.

## 0.8.0

- Profile photos on Windows and Linux. Click the circle beside your name to choose a photo, drag it into place and zoom in.
- Friends see your photo in the network list, chat and properties. Both PCs need Elo 0.8.0 or later to see photos.
- Only the circular crop travels to friends through the encrypted tunnel. The original file and its metadata stay on your PC.

## 0.7.0

- Elo for Windows 10 (version 1809 or newer, 32 and 64 bits) and Windows 11. The same networks, window, chat and files as on Linux, so friends on both systems play together.
- When both PCs run 0.7.0, they compare member lists, addresses and chat availability and retry missing updates after packet loss.
- A friend who quits right after connecting shows up as gone at once.
- Fewer writes to the disk when many friends come online together.
- In the chat, the cursor stays in the message field after a click on another button.
- Two files with the same name, accepted before the first one is complete, are both kept.
- The service checks the source port of messages from a friend’s Elo service.
- With protection on, game discovery traffic is filtered to keep it away from system services such as Remote Desktop.

## 0.6.0

- Chat with a friend: click the balloon next to the name. Text and emoji, directly from PC to PC. It opens only while both are online, and nothing is saved on the disk.
- Files in the chat, of any size and at the full speed of the connection. Nothing is sent before the other side accepts.
- You choose where each file goes, or set a folder in the settings and turn off the question.
- Messages show up as a notification, and a click on it opens the chat.
- Larger networks: up to 255 members each, and up to 64 networks. Before it was 32 and 8.
- A quiet connection is no longer taken for a lost one.

## 0.5.0

- Ping a friend from the window: right click, Ping. It shows the delay each second, with the lowest, the average, the highest and the lost ones.
- Properties of a friend: addresses, kind of connection, speed, traffic, version of Elo, keys and more.
- IPv6 inside the network: every PC also has a fixed address that starts with fd66:e10, even when the provider has no IPv6. Both friends need this version.
- The protection covers IPv6 too, and a friend's PC cannot pose as your router.
- In the terminal: elod ping NAME.

## 0.4.0

- First public version.
- Networks between friends with one invitation code, up to 32 members each.
- Direct paths over IPv6, IPv4 and TCP, encrypted by WireGuard in the kernel. No accounts and no relay.
- Protection on by default: friends reach only the ports you allow, TCP and UDP together or apart.
- Updates inside the app, from GitHub or GitLab, installed only when signed by the project.
