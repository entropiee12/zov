fn main() {
    let mut sum: i32 = 0;
    for i in 0..2_000_000i32 {
        sum += (i * 17 + 23) & 1023;
    }
    assert_eq!(sum, 1_022_996_800);
}
