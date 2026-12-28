# Android trusted peer recovery checks

These checks belong to the interconnect worktree. They do not build or install an APK, invoke NSD, change a network, or access real pairing data.

Run from the checkout:

    .\integrations\interconnect-topdrop\tools\check-peer-trust.ps1 -OutputDirectory artifacts\interconnect\<new-directory>

The runner preserves old output directories. It compiles only Android-free trust policies and owned fixtures, creates a synthetic PKCS12 fixture, starts a bounded loopback TLS server, and analyses Android sources without generating their classes.

## Production entry points

- TrustedPeerDiscovery.resolve(Context, binding, cancelled) is a worker-thread operation with a 12-second deadline. It first tries the saved endpoint. Failed discovery has a 30-second cooldown; a network event resets it. Verified transports have a short 10-second cache.
- TrustedPeerDiscovery.networkChanged(Context) invalidates the locator generation and cached Network. Ordinary pinned connections bind to the discovered Network only for the verified endpoint.
- TrustedPeerDiscovery.learnConnected(Context, binding, connection) is called after a successful, pinned legacy connection. It learns the actual TLS certificate's SPKI, never a public key claimed in JSON.
- PrivateStore.compareAndSetTransport(expectedBinding, expectedRevision, endpoint, peerId, leafPin) returns the new snapshot or null when pairing/revision changed. Callers cannot use an old result to replace a new pairing.

DNS-SD uses Android's NsdManager and _magic-link._tcp. Only one service resolution is outstanding; late callbacks are rejected by a production-shared lifecycle policy. At most six addresses are probed, including the saved endpoint. Discovery and callback stop attempts are bounded. No all-network address scan or additional runtime library is used.

## Trust and compatibility

Ordinary PinnedClient requests use the saved SPKI when available, otherwise the existing exact certificate pin. Both check certificate validity. The hostname decision is local to the pinned connection; there is no global TLS override.

Unknown-certificate bootstrap is confined to the POST /v3/peer/probe transport, which has no Authorization header and sends only the source UUID and a random nonce. Saving a candidate requires all of: canonical RFC1918 IPv4 and compatible port, nonce/source/endpoint equality, actual TLS SPKI equality, and the HMAC proof under the already saved token. A saved SPKI cannot be replaced by a different key. Only a 401 authenticated by the saved SPKI, or the original endpoint's exact legacy pin, terminates the receive authorization; unknown bootstrap errors and 429 do not.

Old r5 has no probe API. A 404 fallback is allowed only at the original endpoint with the exact old pin or already saved SPKI. It does not claim discovery succeeded. TopReceiveService's successful legacy link can subsequently learn SPKI. File/calendar-only operation against old r5 may keep the old certificate pin until such a successful learning path; no automatic foreign-certificate acceptance is added.

An original encrypted v22 record without transportRevision is decorated on load with its historical stable binding and legacyJobsAllowed=true, without writing the decoration. Explicit savePair/new pairing and clearPair always revoke that legacy-job qualification. The first authenticated CAS migration preserves original v22 eligibility; later migrations cannot grant it. Revisions remain monotonic through encrypted tombstones, preventing old callbacks after unlink/re-pair.

## Evidence boundaries

Crypto and TLS checks execute the production PeerTrust implementation, including a Node/Java HMAC golden vector. Binding/store checks extract actual SyncEngine bindingId/sameTarget/legacyBinding and actual PrivateStore savePair/loadPair/compareAndSetTransport methods. The fixture replaces only the JSON container and encrypted raw read/write boundary with owned in-memory data; it does not validate Android Keystore or disk crash recovery on a device.

NSD lifecycle and candidate checks use production-shared pure policies with fake callback order, not a live Android NsdManager. Real OEM/background policy, Android local-network permission, hotspot DNS-SD, VPN routing, multicast isolation, and end-to-end device transfer remain manual acceptance.
