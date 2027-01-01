#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Sign in with an account that only an LDAP directory has. The directory also
# gives the group with the permission. Then also answer a question for a code.
#
# Usage: directory.sh BUILD_DIRECTORY
#
# The script changes the computer, thus use it only on a test machine. It must
# start as root. It needs slapd, ldap-utils, nslcd, libnss-ldapd, libpam-ldapd,
# libpam-oath, oathtool, openssl, Xvfb and xterm.
set -euo pipefail

build=$(realpath "$1")
port=5998
export DISPLAY=:98
work=$(mktemp -d)
programs=()
rules=$(realpath "$(dirname "$0")/../../packaging/pam/solidvnc.debian")
# Stop the programs. Remove the question for the code, because the codes are only in this test.
finish() {
  kill "${programs[@]}" 2>/dev/null || true
  install -m 644 "$rules" /etc/pam.d/solidvnc
  rm -rf "$work"
}
trap finish EXIT

# Stop with a message and the logs.
#   $1  The message.
fail() {
  echo "FAILED: $1"
  cat "$work/log" "$work/slapd" "$work/nslcd" 2>/dev/null 
  exit 1
}

# Wait for a condition, at most 15 seconds.
#   $1  The message for a failure.
#   $@  The command.
wait_for() {
  local message=$1
  shift
  for _ in {1..75}; do
    if "$@" >/dev/null 2>&1; then return; fi
    sleep 0.2
  done
  fail "$message"
}

# The directory has one user, and one group with this user.
chmod 755 "$work"
mkdir "$work/data" "$work/config"
# The library for LDAP replaces localhost with the name of the computer.
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=localhost -addext "subjectAltName=DNS:localhost,DNS:$(hostname -f)" \
  -keyout "$work/key.pem" -out "$work/certificate.pem" 2>/dev/null
secret=$(openssl rand -hex 12)
cat >"$work/slapd.conf" <<END
include /etc/ldap/schema/core.schema
include /etc/ldap/schema/cosine.schema
include /etc/ldap/schema/nis.schema
modulepath /usr/lib/ldap
moduleload back_mdb
TLSCertificateFile $work/certificate.pem
TLSCertificateKeyFile $work/key.pem
database mdb
maxsize 10485760
suffix dc=example,dc=com
directory $work/data
END
# AppArmor lets the program slapd use only its own directories. It does not limit a copy.
install -m 755 "$(command -v slapd)" "$work/program"
"$work/program" -T add -f "$work/slapd.conf" 2>"$work/slapd" <<END || fail 'The directory has no data.'
dn: dc=example,dc=com
objectClass: domain
dc: example

dn: uid=carol,dc=example,dc=com
objectClass: account
objectClass: posixAccount
uid: carol
cn: Carol
uidNumber: 54321
gidNumber: 54322
homeDirectory: /nonexistent
userPassword: $(slappasswd -s "$secret")

dn: cn=helpers,dc=example,dc=com
objectClass: posixGroup
cn: helpers
gidNumber: 54323
memberUid: carol
END
"$work/program" -d stats -f "$work/slapd.conf" -h ldaps://localhost:6360 >>"$work/slapd" 2>&1 & programs+=($!)
wait_for 'The directory does not answer.' env LDAPTLS_CACERT="$work/certificate.pem" ldapsearch -x -H ldaps://localhost:6360 -b dc=example,dc=com

# Connect the accounts of the computer to the directory.
cat >/etc/nslcd.conf <<END
uid nslcd
gid nslcd
uri ldaps://localhost:6360
base dc=example,dc=com
tls_reqcert demand
tls_cacertfile $work/certificate.pem
END
sed -i -E 's/^(passwd|group|shadow):.*/\1: files ldap/' /etc/nsswitch.conf
install -m 644 "$rules" /etc/pam.d/solidvnc
pkill -x nslcd || true
mkdir -p /run/nslcd && chown nslcd: /run/nslcd
nslcd -d >"$work/nslcd" 2>&1 & programs+=($!)
wait_for 'The computer does not see the user of the directory.' getent passwd carol
if grep -q '^carol:' /etc/passwd; then fail 'The computer has its own user with this name.'; fi

Xvfb "$DISPLAY" -screen 0 640x480x24 -ac -noreset >/dev/null 2>&1 & programs+=($!)
wait_for 'There is no X server.' test -S /tmp/.X11-unix/X98
xterm -e sleep 100 & programs+=($!)
mkdir "$work/settings"
SOLIDVNC_CONFIG_DIR=$work/settings "$build/solidvnc-server" --port=$port --permissions=@helpers:view >"$work/log" 2>&1 & programs+=($!)
wait_for 'The server did not start.' grep -q ' started ' "$work/log"

# Connect as the user of the directory.
#   $1  The password.
connect() { PROBE_USER=carol PROBE_PASSWORD=$1 "$build/vncprobe" -b 256 127.0.0.1::$port; }
connect "$secret" || fail 'The user of the directory cannot sign in.'
grep -q ' connected .*user="carol"' "$work/log" || fail 'The log does not have the user.'
if connect wrong; then fail 'A wrong password works.'; fi
if connect ''; then fail 'An empty password works.'; fi

# The system also asks for a code from a telephone.
code_key=$(openssl rand -hex 20)
echo "HOTP/T30/6 carol - $code_key" >"$work/codes"
chmod 600 "$work/codes"
echo "auth required pam_oath.so usersfile=$work/codes digits=6 window=1" >>/etc/pam.d/solidvnc
# Connect with a code.
#   $1  The code.
connect_code() { PROBE_USER=carol PROBE_PASSWORD=$secret PROBE_CODE=$1 "$build/sendkeys" 127.0.0.1::$port wait=100; }
connect_code "$(oathtool --totp "$code_key")" | tee "$work/question" || fail 'The user cannot sign in with a code.'
grep -q 'question: .' "$work/question" || fail 'The client did not get the question.'
if connect_code 000000; then fail 'A wrong code works.'; fi
if connect "$secret"; then fail 'A client connects without a code.'; fi
if grep -qF "$secret" "$work/log"; then fail 'The log has the password.'; fi
cat "$work/log"
echo 'PASSED'
