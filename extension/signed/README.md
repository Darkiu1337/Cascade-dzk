# Signed Firefox package

`cascade-firefox-1.0.0-signed.xpi` is the Mozilla AMO-signed **unlisted
(self-distributed)** Firefox package for the extension ID `cascade@cascade.local`.
`install.sh` installs the latest `cascade-firefox-*.xpi` from this directory into
detected Firefox profiles (or uses the path in `CASCADE_FIREFOX_XPI`).

When the extension version or Firefox sources change, rebuild and re-sign the
package with AMO API credentials, then add the new signed XPI here and remove
the old one:

```sh
cd extension
WEB_EXT_API_KEY="user:..." WEB_EXT_API_SECRET="..." \
  npx --yes web-ext sign --channel=unlisted \
  --source-dir=build/firefox --artifacts-dir=build/signed
cp build/signed/*.xpi signed/cascade-firefox-<version>-signed.xpi
```

Unsigned builds in `extension/build/firefox/` remain available for temporary
loading with `about:debugging`; they cannot be installed permanently in a
release Firefox.
