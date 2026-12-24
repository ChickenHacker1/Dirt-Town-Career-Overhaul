# Save Manager checkpoint formats 1 and 2

Each active Dirt Town profile has its own save-manager directory. The database is save-manager.sqlite3. The profile.id file records the expected database identity. SQLite uses schema version 1, full synchronization, a single local write lock and immediate transactions for multi-row changes.

## Paid Vehicles 0.4.18

Provider `paid_vehicles` uses version 2. Checkpoint key `fleet` starts with a fleet header and holds newline-terminated launch settings, starter placements, inactive legacy scopes and a ledger marker when a separate playthrough inventory exists. Version 1 holds legacy terrain rows with their original prefixes until the provider migrates them. Legacy personal and group keys from terrain never authorize ownership.

The `personal` profile or `isolated` playthrough record holds sorted item IDs and one quantity character per line (0–9 and A–K for 10–20). Zero preserves a sale. Paid trades commit the whole account revision and a unique `trade.<operation ID>` record containing the item ID and signed amount in cents. Physical machine locations stay in the native save. Guest records never enter the host checkpoint.

## Dynamic Missions 0.1.77

The `dynamic_missions` provider writes one `state` record per checkpoint. Data version 2 contains newline-terminated UTF-8 decision rows without the historical `dynamic_missions:2:` prefix. It includes pacing, the optional vanilla default, decisions, submission and delivery states, recorded payouts, purchases, inspections and reputation. Data version 1 is the import envelope containing complete legacy lines. The envelope survives when the provider is absent.

A separate `SM_PLAYTHROUGH` record named `payment.<mission ID>.<zero-based task ordinal>` stores the positive contract reward rounded to cents as a Windows x64 little-endian 64-bit integer. The manager prepares the transaction before the synchronous native credit and confirms the receipt after the provider verifies the balance change. Task ordinals are local to the mission. Vanilla jobs bypass this ledger.

## Native records

| Prefix | Contents |
|---|---|
| sm_save:1: | Profile, playthrough, checkpoint and decimal checksum |
| sm_data:1: | Zero-based index and up to 96 ASCII bytes of provider data |
| sm_save:2: | Profile, playthrough, checkpoint and version 2 decimal checksum |
| sm_data:2: | Zero-based index and up to 96 ASCII bytes of compact provider data |
| linked_saves:1: | Reserved legacy marker. These files are excluded from this build. |

Each ID has 32 lowercase hexadecimal characters. Records are appended through native collection and removed from the view passed to the native class loader. The original range is restored afterwards. Other rows retain their order. No completed binary file is patched.

The data stream is ordered by module and key. Each entry contains module, key, decimal provider version and encoded payload, each terminated by a colon. Version 1 uses lowercase hexadecimal and a 256 KiB stream limit. Version 2 uses standard padded Base64 without line breaks and a 768 KiB stream limit. Provider versions and the SQLite schema are unchanged.

The writer chooses version 1 when its stream and rows fit. Otherwise it checks version 2 against the available space. Both formats use 96-byte chunks with a possibly shorter final chunk. The 65,536-row native limit includes retained game rows and the header. The manager measures the full snapshot before recording a pending write.

The 32-bit FNV-1a checksum covers the three colon-terminated identity fields and the complete encoded stream. Version 2 prepends `2:` to that checksum input. The checksum detects accidental damage. It does not authenticate data. Mixed formats, invalid IDs, duplicate chunks, gaps and conflicting keys block managed writes.

The writer checks the length-prefixed provider rows against the collected snapshot, writes a temporary file under `save-manager/staging` and compares all bytes with the native buffer. It retains the previous file during replacement. Before committing the index it checks the installed file's signature and size, decodes the managed rows with the load decoder and compares the complete encoded rows against the staged copy. The file scan allows for a maximum-sized snapshot plus 1 MiB of trailing game data. Backup rotation follows the index commit.

Recovery repeats the installed-file checks. Pending saves from before 0.1.8 lack the staged copy and file size. They must have matching IDs, a valid checksum and canonical row encoding. Damaged files without a retained predecessor remain unindexed.

## Global credits

Starting in 0.1.10, the profile record `save_manager/global_credits` uses version 1 and a finite Windows x64 double. The manager reserves this module ID. The first managed global payment creates the record. Solo, host and guest sessions that use the same local global account share this revision. Guest sessions never use the host's profile record.

Before applying the native effect, the manager reserves the current revision with an empty payload in `changes`. After the effect it reads the actual balance and commits the confirmed value with the other records. A missing confirmation cannot settle the reservation. Ordinary changes to the active global balance are checked on gameplay frames and before checkpoint collection. Updates require the expected revision and previous value.

The native profile remains the starting source until the first managed payment. Thereafter the database supplies the balance on load. Normal native profile saves copy the active global balance to `owned.toml`. A failed copy does not invalidate the ledger or authorize a second payment.

## SQLite

| Table | Meaning |
|---|---|
| profile | Local profile identity |
| registry | Dormant development data preserved for compatibility |
| plays | Playthrough identity with reserved membership fields |
| checkpoints | Confirmed checkpoint, playthrough, filename and commit sequence |
| pending | Staged checkpoint, launch session, intended file and enrollment reservation |
| pending_data | Exact encoded provider rows and intended native file size for a pending checkpoint. Added to schema 1 in 0.1.8 and removed with its pending row |
| records | Scope owner, module, key, data version, revision and hex payload |
| journal | Transaction request, effect provider and prepared, committed or rolled_back status |
| changes | Pending durable changes awaiting a native receipt |
| effect_scope | Originating playthrough and native credit flag for each pending effect prepared since 0.1.7 |
| migrations | First confirmed managed checkpoint by file |
| legacy_imports | SHA-256 digest of the original native save file and its unique playthrough ID in this profile |

A filename is a discovery hint. A copied checkpoint retains its playthrough identity. A separately started game receives a fresh identity.

Since 0.1.11, solo and host imports without an embedded playthrough ID use the entire selected legacy file to identify the source. The mapping commits before the wallet opens and can exist before the first confirmed checkpoint in `plays`. New games, managed checkpoints and guest sessions bypass it. The `migrations` table tracks destination filenames and cannot identify original imports.

Save Manager adds the scope table and an index of prepared operations to schema 1 without changing existing receipts. The scope row and all reservations are created and cleared in the same transactions. For older pending operations the manager uses the playthrough owners and exact profile records in `changes`. An older mission, vehicle or land payment without a Cash Control reservation uses native credits. A profile-only legacy operation has no recorded originating playthrough.

Cash Control version 2 stores the account choice in the checkpoint key `account`. Choices are `global`, `play/<id>`, `run/<id>` or `import/<key>`. The playthrough or run stores `balance`. Older independent accounts use the SHA-256 hex digest of their original wallet key in profile scope. A managed balance holds a finite native double in Windows x64 byte order. Negative balances are valid. During effect preparation an empty wallet payload in `changes` reserves the revision. It cannot be promoted without the confirmed value.

SQLite records and the terrain file have different lifetimes. Reopening prior terrain leaves durable ownership and financial revisions intact. Gameplay providers remain responsible for reconciling physical assets, avoiding duplicate payouts and handling domain-specific reversals.

## Land Ownership

Version 2 stores newline-delimited parcel records under `land_ownership/parcels` in the checkpoint. The playthrough holds `titles` and `fine.<window-or-job>` receipts. The profile holds `claim.<site-key>` for one-time adoption of unscoped land records. Pre-port land and job repair records enter the migration callback as version 1. Profile class copies in terrain are excluded.
