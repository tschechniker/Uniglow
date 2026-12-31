# APT repository

The workflow `APT repository` builds the repository from the Debian packages of the last five releases and publishes it with GitHub Pages. It runs at the end of every release. If only this step fails, start it again by hand: Actions > APT repository > Run workflow.

`uniglow.asc` is the public key. Everyone who uses the repository has a copy of it. **If the key changes, they get no more updates until they install the new one.** So keep a backup of the private key.

## Set up once

1. Create the key, in a directory of its own. It has no password, because the workflow could not enter it, and does not expire.

   ```sh
   export GNUPGHOME="$(mktemp -d)"
   gpg --batch --passphrase '' --quick-generate-key "Uniglow APT repository" ed25519 sign never
   gpg --armor --export > packaging/apt/uniglow.asc
   gpg --armor --export-secret-keys > ~/uniglow-apt-private.asc
   chmod 600 ~/uniglow-apt-private.asc
   ```

2. On GitHub, open Settings > Environments > `release` and add the secret `APT_SIGNING_KEY` with the content of `~/uniglow-apt-private.asc`.
3. Move `~/uniglow-apt-private.asc` to a safe place, for example a password manager. **Never commit it.** Then delete the directory: `gpgconf --kill gpg-agent; rm -r "$GNUPGHOME"; unset GNUPGHOME`
4. On GitHub, open Settings > Pages and choose **GitHub Actions** as the source.
5. Commit `packaging/apt/uniglow.asc`.
