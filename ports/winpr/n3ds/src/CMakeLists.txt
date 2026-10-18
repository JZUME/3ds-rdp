# WinPR: Windows Portable Runtime
# Nintendo 3DS platform layer (3ds-rdp port, not upstream)
#
# Copied into winpr/libwinpr/n3ds/ by scripts/winpr-3ds-build.sh and added to
# WINPR_CORE by ports/winpr/patches/0002-n3ds-platform-hooks.patch.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

winpr_module_add(n3ds.h n3ds_wait.c n3ds_tls.c n3ds_entropy.c n3ds_compat.c)
