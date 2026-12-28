fn main() {
    let mut sum: i32 = 0;
    for i in 0..2_000_000i32 {
        let left = (i * 17 + 5) & 31;
        let right = (i * 13 + 11) & 15;
        sum += left * right;
    }
    assert_eq!(sum, 231_000_000);
}
