import std;

fn main() {
    var big: u8[80000] = [0; 80000];
    big[0] = 1;
    big[79999] = 2;
    var sum: i64 = 0;
    for i in 0..big.len { sum += big[i]; }
    print(sum);
}
