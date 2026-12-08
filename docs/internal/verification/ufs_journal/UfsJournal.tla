---- MODULE UfsJournal ----
EXTENDS Integers
VARIABLES disk, last, marked, pc, target, buf, live, cut, visible
vars == <<disk, last, marked, pc, target, buf, live, cut, visible>>
Slots == {1, 2}
Other(i) == 3 - i
Missing == -2
Torn == -1
Empty == 0
Prepared == 1
Final == 2

\* One protected, unexpired request. A whole valid write has a new generation.
\* last is its physical slot, replacing a non-wrapping generation counter.
HasValid == \E i \in Slots : disk[i] >= Empty
HasMissing == \E i \in Slots : disk[i] = Missing
Newest == IF disk[last] >= Empty THEN last ELSE Other(last)
Init == /\ disk = <<Missing, Missing>> /\ last = 2 /\ marked = FALSE /\ pc = "load"
        /\ target = 1 /\ buf = Empty /\ live = FALSE /\ cut = FALSE /\ visible = Empty

LoadVirgin == /\ pc = "load" /\ ~HasValid /\ ~marked /\ HasMissing
              /\ buf' = Empty /\ target' = 1 /\ pc' = "write1"
              /\ UNCHANGED <<disk, last, marked, live, cut, visible>>
LoadGood == /\ pc = "load" /\ HasValid /\ buf' = disk[Newest]
            /\ target' = Other(Newest) /\ pc' = "write1"
            /\ UNCHANGED <<disk, last, marked, live, cut, visible>>
RejectMedia == /\ pc = "load" /\ ~HasValid /\ (marked \/ ~HasMissing)
               /\ pc' = "failed" /\ UNCHANGED <<disk, last, marked, target, buf, live, cut, visible>>

BeginPrepare == /\ pc = "ready" /\ buf = Empty /\ buf' = Prepared /\ live' = TRUE
                /\ target' = Other(last) /\ pc' = "write1"
                /\ UNCHANGED <<disk, last, marked, cut, visible>>
\* Includes TakeExecutable with a valid clock, followed by Complete in this boot.
\* A restored PREPARED is INTERRUPTED and cannot execute.
BeginFinal == /\ pc = "ready" /\ buf = Prepared /\ live /\ buf' = Final /\ live' = FALSE
              /\ target' = Other(last) /\ pc' = "write1"
              /\ UNCHANGED <<disk, last, marked, cut, visible>>

Upload == /\ pc \in {"write1","write2"}
          /\ disk' = [disk EXCEPT ![target] = buf] /\ last' = target
          /\ pc' = IF pc = "write1" THEN "verify1" ELSE "verify2"
          /\ UNCHANGED <<marked, target, buf, live, cut, visible>>
VerifyFirst == /\ pc = "verify1" /\ disk[target] = buf
               /\ target' = Other(target) /\ pc' = "write2"
               /\ UNCHANGED <<disk, last, marked, buf, live, cut, visible>>
\* The second exact readback and successful persistent marker publish READY.
VerifySecond == /\ pc = "verify2" /\ disk[target] = buf /\ pc' = "ready" /\ marked' = TRUE
                /\ visible' = IF buf > visible THEN buf ELSE visible
                /\ UNCHANGED <<disk, last, target, buf, live, cut>>
VolatileReset == /\ pc' = "load" /\ target' = 1 /\ buf' = Empty /\ live' = FALSE
ColdReset == /\ VolatileReset /\ UNCHANGED <<disk, last, marked, cut, visible>>
\* Exactly one possible prefix write. The reset retains that prefix, other slot and marker.
CutUpload == /\ ~cut /\ pc \in {"write1","write2"} /\ VolatileReset /\ cut' = TRUE
             /\ disk' = [disk EXCEPT ![target] = Torn] /\ UNCHANGED <<last, marked, visible>>
PollQuiet == /\ pc \in {"ready","failed"} /\ UNCHANGED vars
Next == LoadVirgin \/ LoadGood \/ RejectMedia \/ BeginPrepare \/ BeginFinal
        \/ Upload \/ VerifyFirst \/ VerifySecond \/ CutUpload \/ ColdReset \/ PollQuiet

TypeOK == /\ disk \in [Slots -> {Missing,Torn,Empty,Prepared,Final}]
          /\ last \in Slots /\ target \in Slots /\ buf \in Empty..Final
          /\ visible \in Empty..Final /\ marked \in BOOLEAN /\ live \in BOOLEAN /\ cut \in BOOLEAN
          /\ pc \in {"load","write1","verify1","write2","verify2","ready","failed"}
RetainVisibleRecord == visible = Empty \/ (\E i \in Slots : disk[i] >= visible)
ReadyHasTwoVerifiedCopies == pc # "ready" \/ (marked /\ disk[1] = buf /\ disk[2] = buf /\ buf >= visible)
\* A factory-new store with one interrupted write should remain recoverable by
\* a healthy cold load. Only factory-origin histories are reachable in this model.
FreshLoadCanRecover == ~(pc = "failed" /\ ~marked)

\* Healthy recovery from a surviving snapshot or a virgin store with at least
\* one missing file. No later fault.
RecoveryInit == /\ disk \in [Slots -> {Missing,Torn,Empty,Prepared,Final}]
                /\ last \in Slots /\ marked \in BOOLEAN
                /\ \/ /\ disk[last] >= Empty /\ disk[Other(last)] < Empty
                      /\ (disk[last] > Empty => marked)
                   \/ (~HasValid /\ ~marked /\ HasMissing)
                /\ pc = "load" /\ target = 1 /\ buf = Empty /\ live = FALSE
                /\ cut = TRUE /\ visible = IF HasValid THEN disk[last] ELSE Empty
RecoveryDrive == LoadVirgin \/ LoadGood \/ Upload \/ VerifyFirst \/ VerifySecond
RecoveryNext == RecoveryDrive \/ PollQuiet
RecoverySpec == RecoveryInit /\ [][RecoveryNext]_vars /\ WF_vars(RecoveryDrive)
EventuallyReady == <>(pc = "ready" /\ marked /\ buf = visible)
====
