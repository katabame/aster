%global aster_version %{?version_override}%{!?version_override:0.18.0}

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
Requires:       fcitx5
Requires:       curl
Recommends:     %{name}-settings = %{version}-%{release}

%description
Aster is a Japanese input method for Fcitx5. Kana-kanji conversion is done
by the zenz GPT-2 model (Zenzai) running on llama.cpp. Run
aster-download-model after installing to fetch the model.

%package settings
Summary:        Settings window of the Aster input method
Requires:       %{name}%{?_isa} = %{version}-%{release}

%description settings
A window to edit the user dictionary of Aster and what it has learned, to
choose how words are written, and to make a backup.

%prep
%autosetup -n aster-%{version}

%build
%cmake -DASTER_VERSION=%{version} -DASTER_BUILD_SETTINGS=ON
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
%{_libdir}/fcitx5/aster.so
%{_datadir}/fcitx5/addon/aster.conf
%{_datadir}/fcitx5/inputmethod/aster.conf
%{_datadir}/icons/hicolor/scalable/apps/fcitx-aster.svg
%{_datadir}/aster/

%files settings
%license LICENSE
%{_bindir}/aster-settings
%{_datadir}/applications/aster-settings.desktop
