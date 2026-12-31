---- MODULE WavCheckpoint ----
EXTENDS Naturals
CONSTANT Limit
VARIABLES staged, published, durable, acknowledged, step
vars == <<staged, published, durable, acknowledged, step>>

Init ==
    /\ staged = 0 /\ published = 0 /\ durable = 0 /\ acknowledged = 0
    /\ step = "Writing"

Append ==
    /\ step = "Writing" /\ staged < Limit
    /\ staged' = staged + 1
    /\ UNCHANGED <<published, durable, acknowledged, step>>

Seal ==
    /\ step = "Writing"
    /\ step' = "SyncedScratch"
    /\ UNCHANGED <<staged, published, durable, acknowledged>>

Publish ==
    /\ step = "SyncedScratch"
    /\ published' = staged
    /\ step' = "Renamed"
    /\ UNCHANGED <<staged, durable, acknowledged>>

SyncDirectory ==
    /\ step = "Renamed"
    /\ durable' = published
    /\ step' = "DirectorySynced"
    /\ UNCHANGED <<staged, published, acknowledged>>

Acknowledge ==
    /\ step = "DirectorySynced"
    /\ acknowledged' = durable
    /\ step' = "Writing"
    /\ UNCHANGED <<staged, published, durable>>

Crash ==
    /\ step # "Recovered"
    /\ published' \in {durable, published}
    /\ durable' = published'
    /\ staged' = published'
    /\ step' = "Recovered"
    /\ UNCHANGED acknowledged

ReadRecovered ==
    /\ step = "Recovered"
    /\ UNCHANGED vars

Next == Append \/ Seal \/ Publish \/ SyncDirectory \/ Acknowledge \/ Crash \/ ReadRecovered
Spec == Init /\ [][Next]_vars
RetainsAcknowledged == acknowledged <= durable /\ durable <= published /\ published <= staged
====
