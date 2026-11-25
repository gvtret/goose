import std;
import math;
import os;

fn main() {
    if sin(0.0) != 0.0 || cos(0.0) != 1.0 || pow(2.0, 10.0) != 1024.0 ||
       hypot(3.0, 4.0) != 5.0 {
        write_stdout("FAIL math identities\n");
        exit(1);
    }
    if !(sin(1.0) > 0.8414 && sin(1.0) < 0.8415) {
        write_stdout("FAIL math value\n");
        exit(1);
    }
    write_stdout("ok app-math\n");
}
