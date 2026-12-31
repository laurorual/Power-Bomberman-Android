#!/usr/bin/env bash
# The public version. The owner of the project runs this, after testing on the phone.
#   tools/publish.sh key               makes release.keystore, once. KEEP A COPY of it and of release.properties somewhere else:
#                                      without them nobody who installed the app can ever update it.
#   tools/publish.sh build             dist/PowerBomberman-VERSION.apk, signed with that key and checked for files of the game
#   tools/publish.sh push              the commits
#   tools/publish.sh release           build + push + a release on GitHub (notes: docs/releases/vVERSION.md)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"; umask 077
repo=$(sed -n 's/.*const val REPO = "\(.*\)"/\1/p' app/src/main/java/io/github/laurorual/powerbomberman/Updates.kt)
v=$(cat VERSION); out=dist/PowerBomberman-$v.apk; key=release.keystore; props=release.properties
box() { podman run --rm --network none --security-opt label=disable --userns=keep-id -v "$root:/src" -w /src -e HOME=/tmp localhost/pb-android-build:1 "$@"; }
clean() { [ -z "$(git status --porcelain)" ] || { echo "there are changes without a commit" >&2; exit 1; }; }
build() {
  [ -f $key ] && [ -f $props ] || { echo "no key: tools/publish.sh key" >&2; exit 1; }
  tools/all.sh > /dev/null; tools/apk.sh release > /dev/null
  box sh -c 'B=$(ls -d "$ANDROID_HOME"/build-tools/* | tail -1); . ./'$props'; export PASS
    "$B/zipalign" -f -P 16 4 dist/pb-android-release.apk dist/aligned.apk
    "$B/apksigner" sign --ks '$key' --ks-key-alias pb --ks-pass env:PASS --key-pass env:PASS --out "'"$out"'" dist/aligned.apk
    rm -f dist/aligned.apk dist/pb-android-release.apk "'"$out"'.idsig"; "$B/apksigner" verify --print-certs "'"$out"'" | grep SHA-256'
  chmod 644 "$out"; tools/check-no-game-files.sh "$out"; ls -l "$out"
}
case "${1-}" in
key)
  [ ! -e $key ] || { echo "$key is there already" >&2; exit 1; }
  echo "PASS=$(head -c 24 /dev/urandom | base64 | tr -d '/+=')" > $props
  box sh -c '. ./'$props'; export PASS; keytool -genkeypair -keystore '$key' -storetype PKCS12 -alias pb -keyalg RSA -keysize 4096 -validity 20000 -dname "CN=Power Bomberman for Android" -storepass:env PASS -keypass:env PASS'
  echo "Made $key and $props. Keep a copy of both in a safe place, never in the repository." ;;
build) build ;;
push) clean; tools/check-no-game-files.sh; git remote get-url origin > /dev/null 2>&1 || git remote add origin "https://github.com/$repo.git"; git push -u origin main ;;
release)
  clean; notes=docs/releases/v$v.md; [ -f "$notes" ] || { echo "no notes: $notes" >&2; exit 1; }
  build; "$0" push; gh release create "v$v" "$out" --repo "$repo" --target main --title "v$v" --notes-file "$notes" ;;
*) sed -n '2,8p' "$0"; exit 2 ;;
esac
