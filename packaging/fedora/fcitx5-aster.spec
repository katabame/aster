# LTO took minutes to link the tests and gains little: the conversion itself
# runs in the llama.cpp of Fedora.
%global _lto_cflags %{nil}
%global aster_version %{?version_override}%{!?version_override:0.24.0}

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
BuildRequires:  llama-cpp-devel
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
# (Without the integration test, which needs a model and is not run here.)
%cmake -DASTER_VERSION=%{version} -DASTER_BUILD_SETTINGS=ON \
    -DCMAKE_DISABLE_FIND_PACKAGE_Fcitx5ModuleTestFrontend=ON
%cmake_build

%install
%cmake_install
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
%{_datadir}/fcitx5/addon/aster.conf
%{_datadir}/fcitx5/inputmethod/aster.conf
%{_datadir}/icons/hicolor/scalable/apps/fcitx-aster.svg
%{_datadir}/aster/
%{_datadir}/applications/aster-settings.desktop
