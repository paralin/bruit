---- MODULE DeviceSession ----
VARIABLES state, ring, callback
vars == <<state, ring, callback>>

Init == /\ state = "Closed" /\ ring = FALSE /\ callback = FALSE

Open ==
    /\ state = "Closed"
    /\ state' = "Prepared" /\ ring' = TRUE
    /\ UNCHANGED callback

Start ==
    /\ state = "Prepared"
    /\ state' = "Running"
    /\ UNCHANGED <<ring, callback>>

Enter ==
    /\ state = "Running" /\ ~callback
    /\ callback' = TRUE
    /\ UNCHANGED <<state, ring>>

Exit ==
    /\ callback
    /\ callback' = FALSE
    /\ UNCHANGED <<state, ring>>

Interrupt ==
    /\ state = "Running"
    /\ state' = "Lost"
    /\ UNCHANGED <<ring, callback>>

Close ==
    /\ state \in {"Prepared", "Running", "Lost"}
    /\ state' = "Joining"
    /\ UNCHANGED <<ring, callback>>

Joined ==
    /\ state = "Joining" /\ ~callback
    /\ state' = "Closed" /\ ring' = FALSE
    /\ UNCHANGED callback

CloseError ==
    /\ state = "Joining"
    /\ state' = "Lost"
    /\ UNCHANGED <<ring, callback>>

Idle == /\ state = "Closed" /\ UNCHANGED vars
Next == Open \/ Start \/ Enter \/ Exit \/ Interrupt \/ Close \/ Joined \/ CloseError \/ Idle
Spec == Init /\ [][Next]_vars
CallbackHasBuffer == callback => ring
NoOpenWithoutBuffer == (state = "Closed") = ~ring
====
