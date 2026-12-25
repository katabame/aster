# LTO took minutes to link and gains little.
%global _lto_cflags %{nil}
# Nobody gets the packages with debug information: they took over a minute, too. And as
# many processors as there are pack the other one.
%global debug_package %{nil}
%global _binary_payload w19T0.zstdio
%global aster_version %{?version_override}%{!?version_override:0.25.1}

# Only Aster uses the llama.cpp in here.
%global __provides_exclude_from ^%{_libdir}/aster/.*$
%global __requires_exclude ^lib(llama|ggml).*\\.so.*$

Name:           fcitx5-aster
Version:        %{aster_version}
Release:        1%{?dist}
Summary:        Japanese input method for Fcitx5 powered by Zenzai
License:        MIT
URL:            https://github.com/katabame/aster
Source0:        aster-%{version}.tar.gz

BuildRequires:  cmake
BuildRequires:  gcc-c++
BuildRequires:  extra-cmake-modules
BuildRequires:  fcitx5-devel
# (llama.cpp is built in: that of Fedora is for any x86-64 and three times slower, and
# brings ROCm with it, 2 GiB.)
%ifarch x86_64
BuildRequires:  vulkan-headers
BuildRequires:  vulkan-loader-devel
BuildRequires:  glslc
BuildRequires:  spirv-headers-devel
%endif
BuildRequires:  qt6-qtbase-devel
BuildRequires:  desktop-file-utils
BuildRequires:  curl
Requires:       fcitx5
Requires:       curl
# Until 0.18.0 the settings window was a package of its own.
Provides:       %{name}-settings = %{version}-%{release}
Obsoletes:      %{name}-settings < %{version}-%{release}

%description
Aster is a Japanese input method for Fcitx5. Kana-kanji conversion is done
by the zenz GPT-2 model (Zenzai) running on llama.cpp. Run
aster-download-model after installing to fetch the model, or do it in the
settings window.

%prep
%autosetup -n aster-%{version}

%build
export CFLAGS="%{build_cflags} -g0" CXXFLAGS="%{build_cxxflags} -g0"
# (Without the integration test, which needs a model and is not run here.)
%cmake -DCMAKE_BUILD_TYPE=Release -DASTER_VERSION=%{version} -DASTER_BUILD_SETTINGS=ON \
%ifarch x86_64
    -DASTER_VULKAN=ON \
%endif
    -DCMAKE_DISABLE_FIND_PACKAGE_Fcitx5ModuleTestFrontend=ON
%cmake_build

%install
%cmake_install
# (rpm leaves the symbols in when it makes no debug package.)
%{__strip} --strip-unneeded %{buildroot}%{_bindir}/aster-cli %{buildroot}%{_bindir}/aster-settings \
    %{buildroot}%{_libdir}/fcitx5/aster.so %{buildroot}%{_libdir}/aster/*.so.*.*
rm -rf %{buildroot}%{_docdir}/aster

%check
%{_vpath_builddir}/aster-test
QT_QPA_PLATFORM=offscreen %{_vpath_builddir}/aster-settings-test
desktop-file-validate %{buildroot}%{_datadir}/applications/aster-settings.desktop

%files
%license LICENSE
%doc README.md docs
%{_bindir}/aster-cli
%{_bindir}/aster-download-model
%{_bindir}/aster-settings
%{_libdir}/fcitx5/aster.so
%{_libdir}/aster/
%{_datadir}/fcitx5/addon/aster.conf
%{_datadir}/fcitx5/inputmethod/aster.conf
%{_datadir}/icons/hicolor/scalable/apps/fcitx-aster.svg
%{_datadir}/aster/
%{_datadir}/applications/aster-settings.desktop
