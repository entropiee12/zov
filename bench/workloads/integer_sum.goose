fn main() {
    var sum: i32 = 0;
    for i: i32 in 0..2000000 {
        sum += (i * 17 + 23) & 1023;
    }
    assert(sum == 1022996800);
}
