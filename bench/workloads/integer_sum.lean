def main : IO Unit := do
  let mut sum : UInt32 := 0
  for i in [0:2000000] do
    let value : UInt32 := UInt32.ofNat (i * 17 + 23)
    sum := sum + (value &&& 1023)
  if sum != 1022996800 then throw <| IO.userError "bad checksum"
