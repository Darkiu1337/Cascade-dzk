# Extension keys

`private-key.pem` — RSA 2048 private key that defines Cascade's Chromium extension ID. Keep it
secret. It is only needed to sign/upload the extension to a store; the build itself only reads
`public-key.txt`. Do not reuse Prism's key: a different key means a different ID and no collision
with an installed Prism extension.

`public-key.txt` — base64 DER SubjectPublicKeyInfo (what Chrome's manifest `key` field expects):

```
openssl rsa -in keys/private-key.pem -pubout -outform DER | base64 -w0 > keys/public-key.txt
```

## Extension ID derivation

Chrome derives the ID from the SHA-256 of the DER public key:

1. Take the first 16 bytes of `SHA-256(public-key DER)`.
2. Write them as 32 hex nibbles.
3. Map each nibble `0`–`9`, `a`–`f` to `a`–`p` (`0`→`a`, `1`→`b`, …, `f`→`p`).

For this key the ID is `mfnbbccdojpoliahghmaedkjccgognfo` (also in `extension-id.txt`). Reproduce it:

```
openssl rsa -in keys/private-key.pem -pubout -outform DER \
  | openssl dgst -sha256 -binary \
  | head -c 16 \
  | od -An -tx1 -v | tr -d ' \n' \
  | perl -pe 's/([0-9a-f])/chr(97+hex($1))/ge'
```

The native messaging host `dev.cascade.host` must allow this origin
(`chrome-extension://mfnbbccdojpoliahghmaedkjccgognfo/`) in its
`allowed_origins`. Registration files are created by the Cascade app's install script, not by this
extension.
