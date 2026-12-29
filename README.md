# System Monitor NG

What is using the computer, in plain words. A program of its own (`ng-system-monitor`), beside KDE's System Monitor,
which it leaves as it is. It reads the figures with KDE's own library, libksysguard.

## What it shows

- **Processes**: the open apps, what runs in the background and the system, each app as one row that opens on its
  processes. CPU, memory, disk, network and GPU, with a tint that grows with the use; the totals are above the columns.
  "Details" lists every process instead. The order stands still while the pointer is on the list.
- **The side panel**: the last minute of what is chosen, and three buttons. *Close* asks it to quit, *Slow down* gives it
  a smaller share of the processor when others need it (what shares its systemd unit with other programs can only be
  given a lower priority, and the panel says so), *Force close* ends it at once, after asking.
  The pieces of the system have no buttons, and the code behind them refuses too (`src/processcontrol.cpp`).
- **The menu** (right click, the Menu key or Shift+F10) of an app or a process: the same, and which cores it may use,
  its program's folder, its PID.
- **Performance**: CPU, memory, disk, network and GPU, with the last minute, who uses the most, and the details the
  computer has sensors for. The processor also core by core: the two
  threads of a core one over the other or each in a graph of its own, and performance (P) and efficiency (E) cores told apart where there are both.
  Disk and network have a line for each way, or one for both; the memory is what the programs use and, on it, the cache.
  The graphs flow without a pause; the button beside the title makes them move twice a second, every second or every two instead, which is lighter on a battery.
- **This computer**, at the bottom left (a button in a narrow window): its name, the distribution, Plasma, the kernel, the
  processor, the graphics card, the memory and how long it has been on. Below it who is connected, one line for each
  user: at this computer, on a text console or from another host, and since when. logind tells it, and the account
  service the names and the pictures; without logind it is left out.
- **Save**, at the top: the processes as a table (CSV, all of them or the ones searched for), or the graphs as a picture.
- **Administrator**, at the bottom left: with the password the pieces of the system can be managed too, one at a time and
  always after a question. The window does not run as root: `pkexec` starts a small helper (`src/helper.cpp`) that can
  only end, slow down or limit to some cores the process it is told, and that ends with the window. The kernel's threads
  and the first process are refused there too. What was slowed this way goes back when it ends.

Keys: Ctrl+F searches (an app, a process or a PID), the arrows move in the list and open and close its rows, Ctrl+1 and
Ctrl+2 change page.

## What the figures mean

- **CPU** is the share of the whole machine: 100% is every core busy. Commands that begin and end between two looks have
  a row of their own, "Short commands", when they add up to something.
- **Memory** of an app is the sum of its processes' proportional share (PSS), where shared libraries are counted once.
  For other users' processes, which cannot be read that way, it is the memory they share with nobody.
- **n/a**: the system does not tell. It is never shown as zero. The disk use of other users' processes is one of these.
  **≥** is the part that is known, when some process of the app does not tell. On the Performance page what no app
  answers for is "The rest".
- **Disk** of an app is what it asked for, the total what the disks are doing; **Network** of an app includes the traffic
  inside the computer, the total does not.
- **GPU** of an app is read from the kernel's DRM drivers (`src/gpuuse.cpp`), or from libksysguard with NVIDIA's.
- While the window is minimised the processes are not looked at, and their last minute starts again after. The graphs of
  the Performance page go on for five minutes, then they stop too.
- Which app has a window open comes from KWin, which tells it only to the installed desktop file.

## Building

```
cmake -B build -DCMAKE_INSTALL_PREFIX=/opt/ng/system-monitor-ng
cmake --build build
sudo cmake --install build
```

The administrator's button is there only if the helper and its folders belong to root. polkit reads its description from
`/usr/share/polkit-1/actions` alone: with another prefix copy `org.ng.systemmonitor.policy` there, or the question for
the password is in polkit's own words.

It needs Qt 6.8, KDE Frameworks 6.20, libksysguard, KWayland and libudev; ksystemstats at run time.

## Tests

`ctest --test-dir build` runs the checks of the grouping, of the process control, on processes they start
themselves, and of who is connected, with a pretend logind on a bus of their own. `autotests/hidden.sh` runs the window in a KWin nobody sees and takes its pictures.

## License

GPL-2.0-or-later (see `LICENSES/`).
