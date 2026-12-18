%global aster_version %{?version_override}%{!?version_override:0.14.1}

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
Requires:       fcitx5
Requires:       curl

%description
Aster is a Japanese input method for Fcitx5. Kana-kanji conversion is done
by the zenz GPT-2 model (Zenzai) running on llama.cpp. Run
aster-download-model after installing to fetch the model.

%prep
%autosetup -n aster-%{version}

%build
%cmake -DASTER_VERSION=%{version}
%cmake_build

%install
%cmake_install
rm -rf %{buildroot}%{_docdir}/aster

%check
%{_vpath_builddir}/aster-test

%files
%license LICENSE
%doc README.md
%{_bindir}/aster-cli
%{_bindir}/aster-download-model
%{_libdir}/fcitx5/aster.so
%{_datadir}/fcitx5/addon/aster.conf
%{_datadir}/fcitx5/inputmethod/aster.conf
%{_datadir}/icons/hicolor/scalable/apps/fcitx-aster.svg
%{_datadir}/aster/
