# SPDX-License-Identifier: GPL-3.0-only
# A package upgrade must leave the opt-in rule alone.
if [ "$1" -eq 0 ] && [ -f /etc/pam.d/kde ] && grep -q '^# BEGIN Kesame v1$' /etc/pam.d/kde; then
    /usr/bin/kesame disable || exit 1
fi
