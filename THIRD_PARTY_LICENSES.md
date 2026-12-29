# Third-Party Licenses & Notices

Desk2XR itself is open-source software licensed under the GNU General Public License v3.0 or later (`GPL-3.0-or-later`). The following permissive-licensed third-party components are optionally bundled or used when building the corresponding Desk2XR components.

## `tailscale.com/tsnet` (Tailscale)

- **License**: BSD 3-Clause License (`BSD-3-Clause`)
- **Copyright**: Copyright (c) Tailscale Inc. & AUTHORS
- **Source**: https://github.com/tailscale/tailscale (`go` module `tailscale.com`, pinned in `tsbridge/go.mod`)
- **Usage in Desk2XR**:
  - Compiled into the optional `desk2xr-tsbridge` sidecar binary for Windows, macOS, and Ubuntu Linux hosts (`tsbridge/cmd/desk2xr-tsbridge/`) and into `libdesk2xr_tsnet.so` for Android XR (`tsbridge/cmd/android-jni/`).
  - Built with `-tags` including `ts_omit_logtail` so no Tailscale telemetry logs are uploaded.
  - A companion `NOTICE.txt` file is staged and distributed alongside `desk2xr-tsbridge` across Windows, macOS, and Linux packages.

### BSD 3-Clause License Summary

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution.
3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## OpenVR SDK (`openvr_driver.h`)

- **License**: BSD 3-Clause License (`BSD-3-Clause`, full text in `host-windows/third_party/openvr/LICENSE`)
- **Copyright**: Copyright (c) 2015, Valve Corporation
- **Source**: https://github.com/ValveSoftware/openvr (tag `v2.18.4`)
- **Usage in Desk2XR**:
  - `host-windows/third_party/openvr/openvr_driver.h` is compiled into the optional `driver_desk2xr.dll` SteamVR driver component (`host-windows/src/vr_driver_dll.cpp`).

### BSD 3-Clause License Summary

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or other materials provided with the distribution.
3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
