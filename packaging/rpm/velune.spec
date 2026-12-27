Name:           velune
Version:        0.8.2
Release:        1%{?dist}
Summary:        Qt Quick media player for Linux
License:        GPL-3.0-only
URL:            https://github.com/atlasju/velune
Source0:        %{url}/releases/download/v%{version}/%{name}-%{version}.tar.gz
ExclusiveArch:  x86_64

BuildRequires:  gcc-c++
BuildRequires:  cmake >= 3.22
BuildRequires:  ninja-build
BuildRequires:  pkgconfig(Qt6Quick) >= 6.6
BuildRequires:  qt6-linguist
BuildRequires:  pkgconfig(gio-2.0)
BuildRequires:  pkgconfig(mpv) >= 2.0
BuildRequires:  pkgconfig(libavcodec)
BuildRequires:  pkgconfig(libavformat)
BuildRequires:  pkgconfig(libavutil)
BuildRequires:  pkgconfig(libswscale)
BuildRequires:  desktop-file-utils

Requires:       hicolor-icon-theme
Requires:       qt6-qtdeclarative
Requires:       qt6-qtsvg
Recommends:     gvfs-smb
Recommends:     qt6-qtwayland

%description
Velune plays local files, network URLs and mounted SMB files. It provides
playlists, chapter navigation, timeline previews and in-window audio and
subtitle controls.

This build uses software rendering and the Fedora libmpv library.

%prep
%autosetup

%build
%set_build_flags
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_INSTALL_PREFIX=%{_prefix} -DCMAKE_INSTALL_LIBDIR=%{_lib} \
    -DVELUNE_VULKAN=OFF -DBUILD_TESTING=OFF
cmake --build build --parallel "%{getncpus}"

%install
DESTDIR=%{buildroot} cmake --install build

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/velune.desktop

%files
%license LICENSE NOTICE
%{_bindir}/velune
%{_datadir}/applications/velune.desktop
%{_datadir}/icons/hicolor/512x512/apps/velune.png
%{_datadir}/icons/hicolor/scalable/apps/velune.svg

%changelog
* Sun Dec 27 2026 Velune <11212258+atlasju@users.noreply.github.com> - 0.8.2-1
- Package Velune 0.8.2 for Fedora.
