def main : IO Unit := do
  let mut sum : UInt32 := 0
  for i in [0:2000000] do
    let left : UInt32 := UInt32.ofNat (i * 17 + 5) &&& 31
    let right : UInt32 := UInt32.ofNat (i * 13 + 11) &&& 15
    sum := sum + left * right
  if sum != 231000000 then throw <| IO.userError "bad dot-product checksum"
