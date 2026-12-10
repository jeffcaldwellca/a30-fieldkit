Field Kit Tor

Field Kit can make SSH reachable as a Tor onion service. This folder holds the
files that keep it the same from one run to the next.

onion/               Created by Field Kit after the first run. It holds the
                     address (hostname) and the secret key for it. To get a new
                     address: turn remote access off, delete this folder, then
                     turn remote access on again.
authorized_clients/  Optional. Put one <name>.auth file per client here to
                     limit who can connect over Tor.

Anyone who gets a copy of the secret key (hs_ed25519_secret_key) can pretend to
be your address, so keep this card safe.

Tor runs the onion service in single-onion (non-anonymous) mode. Tor refuses to
reuse these keys if that mode is later turned off, so don't copy them into an
ordinary Tor setup.
