# Remote access over Tor

Field Kit can make its SSH server reachable from anywhere, through Tor, without
port forwarding, a VPN or an account. Tor is run by volunteers, and the A30
connects out to it, so it works from behind most routers.

- [What it is](#what-it-is)
- [Turn it on](#turn-it-on)
- [On your laptop](#on-your-laptop)
- [On a phone](#on-a-phone)
- [Only your laptop (client authorization)](#only-your-laptop-client-authorization)
- [What it costs](#what-it-costs)
- [When it stops](#when-it-stops)
- [The address](#the-address)

## What it is

Field Kit starts Tor with an onion service that points at the SSH server
(`127.0.0.1`, on the `[ssh] port`, 1337 by default). You get a `.onion` address.
Nothing else on the device is reachable this way. You still need your key in
`App/FieldKit/ssh/authorized_keys`: see [SSH.md](SSH.md).

Field Kit turns on the A30's loopback interface (`lo`, `127.0.0.1`), which
spruceOS leaves off. Tor can't reach the SSH server without it. It stays on
until the next reboot.

Tor runs as root, like the rest of Field Kit. Tor's seccomp sandbox isn't
available on the A30's 3.4 kernel, so it runs without one.

On the A30, Tor bootstrapped in about 21 seconds and used about 23 MB of memory.

## Turn it on

- **In Presets:** choose **Remote (Tor): off**. It starts SSH if SSH is off, then
  Tor, and opens the connect screen. The screen shows the progress, then the
  address, a QR code of it and an `ssh` command to copy. Press **X** on that
  screen to stop remote access, or **B** to go back and leave it running.
- **At every start:** set `[tor] start_with_app = yes` in `fieldkit.conf`.
- **From a shell or over SSH:** `fieldkit --tor-start`. It returns at once.
  `fieldkit --status` shows the address when Tor is ready, and
  `fieldkit --tor-stop` turns it off again.

The Presets item reads **Remote (Tor): connecting 40%** while Tor starts, and
**Remote (Tor): on** when the address is ready. If Tor stopped and Field Kit is
about to restart it, it reads **Remote (Tor): restarting**: remote access is
still on. The status bar shows **TOR**: dim while connecting or restarting,
light blue when reachable and red if it stopped with a note.

If the clock was never set, Field Kit syncs it first. Tor needs the right time
(see [What it costs](#what-it-costs)).

## On your laptop

1. Install Tor and start it. It gives you a SOCKS proxy on `127.0.0.1:9050`:

   ```sh
   brew install tor && brew services start tor    # macOS
   sudo apt install tor                           # Debian, Ubuntu
   ```

2. Add this to `~/.ssh/config`, with your own address:

   ```
   Host a30-tor
       HostName <address>.onion
       Port 1337
       User root
       ProxyCommand nc -X 5 -x 127.0.0.1:9050 %h %p
   ```

3. Connect:

   ```sh
   ssh a30-tor
   ```

Without a config entry, the connect screen's one-liner works too:

```sh
ssh -o ProxyCommand='nc -X 5 -x 127.0.0.1:9050 %h %p' -p 1337 root@<address>.onion
```

Use the same key as for ordinary SSH. If you changed `[ssh] port`, change `Port`.

## On a phone

1. Install Orbot (Android) or another Tor app and start it.
2. In an SSH app that supports a SOCKS proxy, set the proxy to `127.0.0.1`, port
   `9050` (Orbot's SOCKS port may differ: check its settings).
3. Connect to the `.onion` address on port 1337 as `root`, with your key.

## Only your laptop (client authorization)

By default, anyone who knows the address can reach the SSH login (they still
can't get in without a key). With client authorization, Tor itself refuses
everyone except the clients you list. They don't even see that a service is there.

Make an x25519 key pair on your laptop. Tor wants both keys as base32 without
padding. This needs OpenSSL 3 or later and Python 3 (macOS's own `openssl` is
LibreSSL and can't make x25519 keys; use Homebrew's):

```sh
openssl genpkey -algorithm x25519 -out client.pem
python3 -c '
import base64, subprocess
def b32(args):
    raw = subprocess.check_output(["openssl", "pkey", "-in", "client.pem"] + args)
    return base64.b32encode(raw[-32:]).decode().rstrip("=")
print("private:", b32(["-outform", "DER"]))
print("public: ", b32(["-pubout", "-outform", "DER"]))
'
```

Each key is 52 characters. Then:

1. **On the SD card**, make `App/FieldKit/tor/authorized_clients/laptop.auth`
   (any name ending in `.auth`) containing one line:

   ```
   descriptor:x25519:<public key>
   ```

2. **On your laptop**, put a file ending in `.auth_private` in Tor's
   `ClientOnionAuthDir` (add `ClientOnionAuthDir /path/to/dir` to `torrc` if it
   isn't set; on a Debian package install it's `/var/lib/tor/onion_auth`, and
   the folder must be readable by the `tor` user only). It has one line: the
   address without `.onion`, then the private key:

   ```
   <56-character address>:descriptor:x25519:<private key>
   ```

3. Restart Tor on the laptop, and restart remote access on the A30 (choose
   **Remote (Tor)** and press **X**, then choose it again).

Keep `client.pem` and the private key secret. Delete the `.auth` file and restart
to remove a client.

If a `.auth` file isn't exactly `descriptor:x25519:` and a 52-character key,
remote access doesn't start and says which file is wrong. Tor would skip such a
file, and with no valid file left it would let everyone through.

The key-pair steps above were checked with OpenSSL 3: the keys come out 52 characters
long, and the public key matches the private one. They haven't been tried against
a real Tor client and service yet.

## What it costs

- **Your network's public IP is visible to Tor relays.** Field Kit runs the
  onion service in Tor's single-onion mode. It cuts the lag, but the service
  isn't anonymous: it's announced as non-anonymous, and relays can see the public
  IP of the network the A30 is on. Tor refuses to reuse the keys if that mode is later turned off,
  so don't copy them into an ordinary Tor setup.
- **Lag.** Expect a noticeable delay on each keystroke, and slow transfers.
  `scp` and `rsync` work, but a big copy takes a while. Use `tmux` for long jobs.
- **The clock must be right.** Tor won't connect, or reports "clock skew", if the
  clock is far off. Use **Set clock** or **Sync clock (NTP)** in Presets. Field Kit
  syncs the clock when you turn remote access on, if it was never set.
- **Tor may be blocked or noticed.** Tor connects out from the network you're
  on. Some networks block it, and others log it. Check your rules of engagement
  allow it before you turn it on. After 3 minutes without a connection, the
  screen says "Tor may be blocked on this network".
- **Tor's files** (about 8 MB) go in `/tmp/fieldkit-tor`, because the A30's `/run`
  is only 512 KB. They're gone at reboot.

## When it stops

- **It follows SSH.** Stopping SSH stops Tor: choosing **SSH: on**,
  `fieldkit --ssh-stop`, or SSH turning itself off after `[ssh] stop_after_idle`
  minutes with nobody connected. A login over Tor counts as connected.
- **Leaving the app:** Tor stops with SSH unless **SSH after exit** is **stays
  on**. Then both keep running.
- **Remote access started SSH?** Turning remote access off also turns SSH off. If
  SSH was already on, it stays on.
- **If Tor dies,** Field Kit restarts it, at most once a minute. After 5 failures
  in a row it gives up and leaves a note: "Tor stopped and couldn't be restarted
  after 5 tries. Choose Remote (Tor) to start it again." The note shows on the
  connect screen and in `fieldkit --status`.

## The address

- The address and its secret key are saved on the SD card in
  `App/FieldKit/tor/onion/`, so the address is the same after a reboot.
- To get a new address, turn remote access off, delete that folder, then turn
  remote access on again. While it's on, Field Kit saves the keys back to the
  card every few seconds.
- The key file, `hs_ed25519_secret_key`, lets anyone who has a copy pretend to be
  your address. Keep the card safe, and don't post the folder. If you copy back
  just that file from a backup, Field Kit uses it and the address comes back.
- Logs of SSH sessions that came in over Tor say `via Tor` where they would
  show the client's address, because Tor connects from `127.0.0.1`. The same goes
  for `fieldkit --status`.
