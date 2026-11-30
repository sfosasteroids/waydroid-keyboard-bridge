Name:       waydroid-keyboard-bridge
Version:    0.3.1
Release:    1
Summary:    Sailfish keyboard for Waydroid's Android apps
License:    GPLv2+
URL:        https://github.com/sailfishos
Source0:    %{name}-%{version}.tar.bz2
BuildRequires:  pkgconfig(gio-2.0)
BuildRequires:  pkgconfig(gio-unix-2.0)
BuildRequires:  pkgconfig(libgbinder)
BuildRequires:  pkgconfig(libglibutil)
BuildRequires:  pkgconfig(libresource-glib)
BuildRequires:  systemd
Requires:   maliit-framework-wayland
%{?systemd_requires}

%description
Android's input method on Waydroid (SailfishKeyboard, in
waydroid-sailfish-overlay) asks this service through binder for a
keyboard when a text field has focus; it shows the Sailfish keyboard
(maliit-server) over the Android app's window and passes on what is
typed, as App Support does. Only Android's system uid, which the input
method runs as, can use it.

It also makes calls in Android apps calls on Sailfish OS: Android's audio
mode comes through it, and during a call it holds an "aliencall" resource
set (the audio policy routes Android's voice streams as a call; its
xpolicy drop-in classifies them) and tells mce a call is active.

%prep
%setup -q -n %{name}-%{version}

%build
%make_build

%install
%make_install PREFIX=%{_prefix} LIBEXECDIR=%{_libexecdir} USERUNITDIR=%{_userunitdir}
mkdir -p %{buildroot}%{_userunitdir}/user-session.target.wants
ln -s ../waydroid-keyboard-bridge.service \
    %{buildroot}%{_userunitdir}/user-session.target.wants/waydroid-keyboard-bridge.service

%files
%config %{_sysconfdir}/pulse/xpolicy.conf.d/waydroid-audio.conf
%{_libexecdir}/waydroid-keyboard-bridge
%{_userunitdir}/waydroid-keyboard-bridge.service
%{_userunitdir}/user-session.target.wants/waydroid-keyboard-bridge.service
