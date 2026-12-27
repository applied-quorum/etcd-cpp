# Evidence log

Status as of design draft 0.1 — initial results are tracked separately pending review. See [external evidence](docs/DESIGN.md) for the downstream reports.

## First three experiments

1. Grant a lease against a disposable three-node etcd cluster. Measure revoke and drain with normal connectivity. Repeat with outgoing packets dropped before revoke. Use an external watchdog and record censored timeouts separately.
2. Read a prefix at R, delete a matching key before subscription and compare a new watch with a watch starting at R+1. Force compaction in a separate run. Check the resulting cache against a fresh read.
3. Warm up the client and add idle watches in batches. Sample RSS and process thread count before and after each batch. Stop before the test host exceeds its assigned memory or thread budget. Repeat with one hot prefix.

Record the client SHA, compiler, flags, dependency lock, server versions, host, seed, workload and baseline. Keep raw results alongside analysis. Publish unexpected negative results and any viable upstream patch.
