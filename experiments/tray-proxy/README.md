# Experimental tray integration

These fixtures exercise the StatusNotifierItem adapter in an isolated session.
The adapter redirects the launcher's ksni D-Bus connection and relies on internal
`ksni` ELF symbols and stack unwinding. Future upstream changes can invalidate
those assumptions, so the real packaged-launcher test is a release gate.

## Child process identity

`tests/experiment-child-identity.sh` checks that child processes keep their own
D-Bus peer PID. The `fork`, `posix_spawn`, `vfork` and an explicitly constructed
`vfork` environment currently pass. A synthetic tray function verifies that
selective redirection was actually active during the test, and the fixture also
checks preservation of a prior `LD_PRELOAD`. These checks do not prove behavior
for all process creation paths or every environment constructed by upstream.

## Experiments

`tests/experiment-tray-proxy.sh /absolute/path/to/EpicGamesLauncher` builds and
runs the experiment with a private D-Bus daemon, Xvfb and a temporary profile.
The chooser is a stub. It tests a real menu layout, original menu methods,
individual and group activation of the stub, D-Bus peer PID, and helper exit
after the source disappears. The installed-package test is the CI release gate.

The fixture can test layout signal relay and collisions with an upstream menu ID:

```sh
FAKE_ORIG_ID=2147483000 FAKE_CHOICES=0 EGL_PROBE_SIGNAL_TEST=1 \
EGL_EXPERIMENT_FORCE_PROXY=1 \
EGL_EXPERIMENT_LAUNCHER_SCRIPT="$PWD/experiments/tray-proxy/fake-item.py" \
tests/experiment-tray-proxy.sh /usr/bin/python
```

Forced redirection is for this synthetic fixture only; real-binary tests rely on
selective stack detection. `tests/experiment-probe-test.sh` checks that the
probe detects missing, single and duplicated entries, a chooser activation
failure and an incorrect original menu property.

`tests/experiment-multiple.sh` checks independent instances, helper recovery,
and removal of an item while its source process stays alive.

`tests/experiment-helper-crash.sh` checks that the original item is registered
again after the helper exits. Set `EGL_EXPERIMENT_SKIP_HELPER=1` to check the
original tray when the helper never started. These cases were also tested with
a synthetic item against the real Plasma watcher, but not the real signed-in
launcher. Recovery is currently restricted to upstream registrations that use
a D-Bus service name and must not be assumed for every valid registration.

`tests/experiment-transport.sh` reconstructs a registration frame split across
many writes, checks an unrelated method call is unchanged, and passes one Unix
file descriptor. It does not cover descriptor edge cases, limits, disconnection,
failure recovery, credential-sensitive services or all valid D-Bus messages.
