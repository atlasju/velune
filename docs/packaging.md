# Linux packages / Linux 安装包

Download the package for your distribution from [GitHub Releases](https://github.com/atlasju/velune/releases). The package names below are for Velune 0.8.2 on x86-64.

从 [GitHub Releases](https://github.com/atlasju/velune/releases) 下载对应发行版的安装包。以下是 Velune 0.8.2 的 x86-64 文件名。

| Target / 平台 | Install / 安装 |
| --- | --- |
| Arch Linux | `sudo pacman -U ./velune-0.8.2-1-x86_64.pkg.tar.zst` |
| Debian 13 (Trixie) | `sudo apt install ./velune_0.8.2-1.deb13u1_amd64.deb` |
| Fedora 44 | `sudo dnf install ./velune-0.8.2-1.fc44.x86_64.rpm` |

The Arch package includes Velune's Vulkan renderer. The Debian and Fedora packages use software rendering and their system libmpv. Run `sha256sum -c SHA256SUMS.txt --ignore-missing` from the download directory to compare the checksums.

Arch 包包含内嵌 Vulkan 渲染器。Debian 和 Fedora 包使用系统 libmpv 进行软件渲染。下载后可在同一目录执行 `sha256sum -c SHA256SUMS.txt --ignore-missing` 核对校验值。

## Build the packages

Use the `velune-0.8.2.tar.gz` source asset from the release. The archive contains the mpv source and patch needed for the Arch build.

- **Arch Linux**. Run `makepkg -s` in [packaging/arch](../packaging/arch) as an ordinary user. The recipe downloads the matching archive and checks its SHA-256.
- **Debian 13**. Unpack the source archive. In the extracted source directory, copy `packaging/debian` to `debian`, install the dependencies from `debian/control`, then run `dpkg-buildpackage -us -uc -b`.
- **Fedora 44**. Install the `BuildRequires` from [velune.spec](../packaging/rpm/velune.spec), place the source archive in `~/rpmbuild/SOURCES/`, then run `rpmbuild -bb packaging/rpm/velune.spec`.
