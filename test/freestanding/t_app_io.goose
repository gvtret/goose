import std;
import os;

fn main() {
    var data: u8[>..] = [];
    data.append("hi");
    if !write_file("t_app_io.tmp", data) {
        write_stdout("FAIL write\n");
        exit(1);
    }
    var back: u8[>..] = [];
    if !read_file("t_app_io.tmp", back) || back.len != 2 {
        write_stdout("FAIL read\n");
        exit(1);
    }
    if !delete_file("t_app_io.tmp") {
        write_stdout("FAIL delete\n");
        exit(1);
    }
    write_stdout("ok app-io\n");
}
