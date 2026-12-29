# File authorization component checks

Run from the interconnect worktree, using a new ordinary directory in this line's build area:

~~~powershell
& integrations/interconnect-topdrop/tools/check-file-authorization.ps1 -OutputDirectory artifacts\interconnect\file-authorization-unique-run
~~~

The script validates the workspace output boundary, uses locked local Python/JDK/Android SDK read-only, and preserves all earlier runs. It creates only component classes, generated test sources and owned fixture files in the chosen output. It does not build an APK/product, open a network socket, access Android/ADB, change a service or read real pairing/user content.

The actual complete production FileEngine.java, FileStreamClient.java, PeerTrust.java and TransferHistory.java compile unchanged. prepare.py extracts these production portions verbatim:

- SyncEngine State, perform, forgetPair, bindingId/sameTarget/legacyBinding and publish (including real FileEngine notifications).
- FilePanel share selection, binding checks and automatic send decisions. The complete SharedFiles and ComputerShareTarget classes use in-memory Android intents, content grants, and shortcut services. Manifest and share-target XML are checked together. The fixture covers ordinary shares, multi-attachment receipts, stale targets, API levels and quota errors. It cannot predict OEM placement or verify launcher behavior.
- PrivateStore savePair/clearPair/loadPair/compareAndSetTransport qualification and revision checks.
- PinnedClient HttpFailure, hex, bounded read, requireSuccess, RawResponse and HTTPS exchange.

Only Android constructors/UI dispatch/URI access, encrypted-file storage, discovery return values and HTTPS socket creation are facades. JSON uses typed in-memory snapshots; this fixture does not claim to validate a JSON parser, TLS certificate validation, NSD, Android Keystore, Activity lifecycle or a real OEM device. Real trust/TLS checks remain the separate peer-trust suite.

FileAuthorizationChecks drives actual public refreshOffers, retryUpload, receive, cancel and extracted real SyncEngine.forgetPair/publish. Fake HTTPS gates create deterministic races at streaming writes/reads, discovery return and connection return. Tests cover:

- Revocation during real FileStreamClient upload and download, closing current connection before clearing local pairing, no later writes/final receipt, cache preserved.
- Replacement authorization during an upload and during discovery/open; a new authorization does not adopt old tasks.
- Same stable identity across a trusted IP/certificate migration; in-flight requests continue and later requests use the migrated locator.
- Explicit targetBinding and pairTag mismatch, legacy v22 job qualification and authenticated ownership proof.
- Manual pause, explicit retry, success/error cleanup of operationBinding and connection.
- Actual receive after migration keeps an owned restored 8 MiB checkpoint and downloads only the tail; explicit receive under a new pair starts at zero and records its new binding/tag.

The checkpoint is installed as restored owned metadata/cache at the platform boundary; the subsequent receive, decision to reuse/reset, network offset, writes, final full-file hash and completion path are actual production methods. The fixture records writes at the fake encrypted-storage boundary to detect any reset to zero.

Each run writes receipt.json, checks.json, extractions.json, compile diagnostics and complete Android parse/type analysis. The receipt contains the dynamic assertion count, hashes of all Android sources and all new test files, and exact extracted section hashes. Source drift during a run fails the check. Full Android analysis calls parse/analyze only and emits no product classes or APK.

Remaining manual acceptance: real phone background behavior, revoke during physical transfer, real network address change, OEM storage/permission behavior and user experience.
