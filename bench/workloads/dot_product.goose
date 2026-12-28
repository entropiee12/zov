fn main() {
    var sum: i32 = 0;
    for i: i32 in 0..2000000 {
        let left = (i * 17 + 5) & 31;
        let right = (i * 13 + 11) & 15;
        sum += left * right;
    }
    assert(sum == 231000000);
}
