# SPDX-License-Identifier: CC0-1.0
%global commit      17bcb6d8496abbe236beb1118f17dcad03b0fa58
%global shortcommit %(c=%{commit}; echo ${c:0:7})
%global snapdate    202612231902
# snapdate: date and time of the commit (YYYYMMDDHHMM), so that two snapshots of one day sort in order

# System Monitor NG is a program of its own (ng-system-monitor), beside the system's System Monitor, which it leaves
# as it is. Nothing here has to be told to the session: it is found by its command and its desktop file.
# Its helper, which acts on the system's own processes with the administrator's password, is in the package: here it
# belongs to root, as the program asks before it uses it (the desktop's installer, in a home folder, leaves it out).

# The program uses private parts of Qt (a header of its windows', to open where it was left, and what registers its QML
# types), so the package requires the Qt minor version it was built with. When a Fedora moves to a new one, the same
# sources are built again with the macro qtbuilt set to ".qt6.13" before this spec. It must be a fixed text: a value
# read from the build root changes the source package's name between mock's two passes and the build fails.

Name:           system-monitor-ng
Version:        0.1.0^%{snapdate}git%{shortcommit}
Release:        1%{?qtbuilt}%{?dist}
Summary:        See what is using the computer, for the NG desktop
License:        GPL-2.0-or-later
URL:            https://github.com/Morzilla/system-monitor-ng
Source0:        %{url}/archive/%{commit}/system-monitor-ng-%{shortcommit}.tar.gz

BuildRequires:  cmake >= 3.20
BuildRequires:  gcc-c++
BuildRequires:  extra-cmake-modules >= 6.20
BuildRequires:  desktop-file-utils
BuildRequires:  qt6-qtbase-devel >= 6.8
BuildRequires:  qt6-qtbase-private-devel
BuildRequires:  qt6-qtdeclarative-devel
BuildRequires:  cmake(KF6Config) >= 6.20
BuildRequires:  cmake(KF6CoreAddons)
BuildRequires:  cmake(KF6DBusAddons)
BuildRequires:  cmake(KF6I18n)
BuildRequires:  cmake(KF6Kirigami)
BuildRequires:  cmake(KF6Service)
BuildRequires:  cmake(KF6WindowSystem)
BuildRequires:  cmake(KSysGuard)
BuildRequires:  cmake(KWayland)
BuildRequires:  pkgconfig(libudev)
# (used at run time: the pages' controls, and the service that has the machine's sensors)
Requires:       kf6-kirigami >= 6.20
Requires:       kf6-qqc2-desktop-style
Requires:       ksystemstats
# (asks for the administrator's password)
Requires:       polkit
Enhances:       breeze-ng

%description
System Monitor NG shows what is using the computer: a program of its own,
installed beside KDE's System Monitor without replacing it.

- The open apps, the background and the system, each app as one row, with its
  CPU, memory, disk, network and GPU.
- Close, slow down or force an app to close; the pieces of the system are
  protected, and only the administrator can manage them, one at a time.
- Which cores an app may use.
- The machine's performance over the last minute, and who uses the most.
- The list saved as a table, and the graphs as a picture.

%prep
%autosetup -n system-monitor-ng-%{commit}

%build
%cmake -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DKDE_INSTALL_LIBEXECDIR=%{_libexecdir}
%cmake_build

%install
%cmake_install

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/org.ng.systemmonitor.desktop

%files
%license LICENSES/*
%doc README.md
%{_bindir}/ng-system-monitor
%{_libexecdir}/ng-system-monitor-helper
%{_datadir}/polkit-1/actions/org.ng.systemmonitor.policy
%{_datadir}/applications/org.ng.systemmonitor.desktop

%changelog
* Thu Dec 24 2026 Morzilla <3956663+Morzilla@users.noreply.github.com> - 0.1.0^202612231902git17bcb6d-1
- First package
