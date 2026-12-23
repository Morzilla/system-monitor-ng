# SPDX-License-Identifier: CC0-1.0
# (commit and snapdate: to be set to the commit that is packaged)
%global commit      0000000000000000000000000000000000000000
%global shortcommit %(c=%{commit}; echo ${c:0:7})
%global snapdate    202612220000
# snapdate: date and time of the commit (YYYYMMDDHHMM), so that two snapshots of one day sort in order

# System Monitor NG is a program of its own (ng-system-monitor), beside the system's System Monitor, which it leaves
# as it is.

Name:           system-monitor-ng
Version:        0.1.0^%{snapdate}git%{shortcommit}
Release:        1%{?dist}
Summary:        See what is using the computer, for the NG desktop
License:        GPL-2.0-or-later
URL:            https://github.com/Morzilla/system-monitor-ng
Source0:        %{url}/archive/%{commit}/system-monitor-ng-%{shortcommit}.tar.gz

BuildRequires:  cmake >= 3.20
BuildRequires:  gcc-c++
BuildRequires:  extra-cmake-modules
BuildRequires:  desktop-file-utils
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtbase-private-devel
BuildRequires:  qt6-qtdeclarative-devel
BuildRequires:  cmake(KF6Config)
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
Requires:       kf6-kirigami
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
* Tue Dec 22 2026 Morzilla <3956663+Morzilla@users.noreply.github.com> - 0.1.0^202612220000git0000000-1
- First package
