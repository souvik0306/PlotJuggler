# Session restoration tests

This change targets PlotJuggler 3.9.3 (base commit
`238b203e1497e1d6d4e1fe9394df0eefd53b7092`). Recovery is opt-in under
**File → Session recovery → Restore last session at startup**.

Recovery reloads the original files and their saved loader/topic selections,
then restores tabs, panes, curves, colours, ranges, equations and tracker state.
Unplotted signals from the selected topics remain available in the signal list.
Layout-bound files also populate Reload and the recent-file menu.
To restore every topic in a bag, select every topic when first importing it.

Snapshots use the Qt application configuration directory, under
`session/last_session.xml`. The directory is private; writes are atomic and
protected by a process-lifetime lock. Recovery never starts streams or publishers.
An incomplete restore protects the existing snapshot across restarts. Use
**Use current workspace as new session** or `--start-empty` to begin again.
`--clear-session` deletes recovery and prevents saving for that run. Explicit
data/layout/streaming/publishing arguments take precedence over recovery.

## Storage tests

With Qt5 Core, Xml and Test development packages:

```sh
cmake -S plotjuggler_app/tests -B /tmp/pj-session-tests
cmake --build /tmp/pj-session-tests
ctest --test-dir /tmp/pj-session-tests --output-on-failure
```

For older CTest versions, run `ctest --output-on-failure` inside the build
directory. Alternatively configure the application with
`-DPJ_BUILD_SESSION_TESTS=ON` and run its registered tests.

The Ubuntu CI workflow enables this option and runs CTest after building.
Its hosted runners use Ubuntu 22.04 and 24.04; the Noetic industrial_ci job
retains Ubuntu 20.04 coverage inside its ROS container. The bundled
backward-cpp dependency declares a CMake 3.5 policy baseline so it can also
configure under CMake 4 without CI-specific compatibility flags.
The macOS workflow also runs CTest. Alongside the storage tests,
`sol_optional_reference_test` checks that the bundled Lua binding's optional
references bind, rebind and return the original object, including const and
noncopyable objects. This catches the missing `construct()` call rejected by
newer Clang versions.

## Application integration tests

The driver links the application's actual object files, with private access
enabled only for the driver translation unit. It requires a Unix Makefiles
application build, the built ROS bag loader and ROS1 parser plugins, a ROS1
Python environment, and the upstream public `datasamples/sample.ulg.zip`
extracted as `fixtures/sample.ulg`. No ROS master is needed.

Set paths to an empty disposable workspace and the two built plugin directories:

```sh
export PJ_SESSION_TEST_ROOT=/tmp/pj-session-integration
export PJ_SESSION_TEST_PLUGINS='/path/to/core/devel/lib/plotjuggler;/path/to/ros/devel/lib/plotjuggler_ros'
export QT_QPA_PLATFORM=offscreen
mkdir -p "$PJ_SESSION_TEST_ROOT/fixtures" "$PJ_SESSION_TEST_ROOT/evidence"
# Extract datasamples/sample.ulg.zip into the fixtures directory first.
python3 plotjuggler_app/tests/make_fixtures.py
python3 plotjuggler_app/tests/build_driver.py /path/to/core-build \
  plotjuggler_app/tests/session_window_driver.cpp "$PJ_SESSION_TEST_ROOT/session_driver"
python3 plotjuggler_app/tests/run_acceptance.py
```

Use the same runtime library environment as the application. The runner creates
independent HOME/XDG profiles for 44 process checks. Cases cover real ROS/ULog
reloads, unplotted data, Reload controls, scripts, layout state, clean close,
periodic saves, abrupt exit, locking, explicit-input precedence, clearing,
removed sources, streams and protected failure recovery. Logs and JSON results
are written under the disposable workspace. No personal flight log is required.

Validated on Ubuntu 20.04, ROS Noetic and Qt 5.12.8. A full OS reboot has not
been tested. The application still requires access to original source files;
the recovery document stores paths and configuration, not copies of log data.

## Graphical check

Launch with a separate HOME/XDG profile, enable recovery, load a bag and select
all topics. Plot a few signals, close normally, then launch with the same profile
and no data/layout arguments. Confirm the plots return, drag a previously
unplotted signal into a plot, and click Reload. For crash recovery, allow a
periodic save before terminating that test process and reopening it.
