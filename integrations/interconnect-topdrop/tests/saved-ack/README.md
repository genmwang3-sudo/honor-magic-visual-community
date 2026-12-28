# Saved publication versus saved-receipt confirmation

Run the small component suite from the interconnect worktree with a new ordinary output:

~~~powershell
& integrations/interconnect-topdrop/tools/check-saved-ack.ps1 -OutputDirectory artifacts\interconnect\saved-ack-unique-run
~~~

The suite executes the complete current TopReceiveService.receive/download methods with owned bytes and explicit Android/MediaStore/HTTPS facades. It also compiles the exact pre-fix Service from 3528b513 with the same fixture to reproduce the already-published file incorrectly reporting failed. It runs the actual TopDropBroker APIs, the actual renderFiles result consumer, existing topdrop protocol and phone lifecycle regressions, and all Android parse/type analysis. The broker deadline check uses a fake clock and invokes the actual expiry callback entry at the boundary; no minute-long sleep is required.

No product/APK/installer is built, and no phone, ADB, real service or user Downloads is touched. Only existing protocol regressions open owned ephemeral loopback HTTP endpoints. The new phone and broker checks use fake transport without network sockets. Dependencies are locked local toolchains and the unchanged base phone-receive-lifecycle facade; this suite supplies its own targeted overrides.

## Protocol and compatibility

- Content is published once only after full hash verification and MediaStore IS_PENDING=0 succeeds.
- At most two saved metadata requests are made, only with the original binding/credential. No file body or publication is retried.
- If confirmation remains unknown, the phone keeps the published file/history, stops later entries, and states how many were saved and how many remain unsaved. It never sends failed for an already-published index.
- Genuine pre-publication failures send the actual index with optional notSaved:true. Old r5 receivers ignore this extension; old v22 requests without it remain accepted.
- The PC acknowledges saved requests for the same verified job, original credential and index only before 120 seconds from first successful verify. This permits 60 seconds of waiting plus 60 seconds of legitimate late confirmation. An unconfirmed receipt at or beyond 120 seconds returns 410 saved_receipt_expired. Duplicate verify never extends either window. Already-confirmed duplicates remain read-only queries and do not create or rewrite a history record/timestamp.
- Verify alone never means saved. Missing confirmation has a 60-second deadline from first successful verify; duplicate verify does not extend it. The PC then releases the waiting slot and records unknown/unsaved outcomes.
- Legacy failed after verify is conservatively unknown, and cannot overwrite a confirmed saved receipt. Explicit new notSaved:true is only emitted for a file that was not published.
- Re-pairing, revoked credentials or a replacement job cannot claim a previous job. A late valid saved receipt inside that immutable 120-second window may upgrade its own unknown result but never reopens content routes.

## Stable result fields

The existing job.state remains complete/failed/canceled for old native consumers. New consumers must prefer job.outcome and job.message. A compatibility failed state can mean confirmation unknown rather than confirmed failure.

- job.outcome: null while in progress, then complete / partial / unknown / not_saved.
- job.confirmed, job.unknown, job.notSaved: counts, while job.saved remains the old confirmed count.
- job.files: index, id, name, outcome (pending / confirmed / unknown / not_saved), and corresponding confirmed / unknown / not_saved booleans.
- Per-file history status: complete / confirmation_unknown / not_saved; outcome: confirmed / unknown / not_saved.
- Current batch history rows also carry batchOutcome and batchMessage. The existing panel result cells and footer use these fields; layout is unchanged.

The PC says confirmed only for a saved request it actually received. If the saved request arrived but its response was lost, the PC can be complete while the phone still reports that its own confirmation is unknown. If only verify arrived, the PC must say save confirmation unknown, not already saved.

## Manual acceptance boundary

Real MediaStore visibility, OEM storage failures, actual Wi-Fi loss after publication, user-visible native result notifications and physical multi-file transfers remain manual. JSON uses typed in-memory snapshots at the facade boundary; these checks do not claim to test Android Keystore, a JSON parser or real TLS. Each receipt records dynamic check counts and source hashes.
