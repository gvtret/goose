import std;
import os;

struct Job { n: i32 }
struct Result { sum: i32 }

thread_fn worker() {
    loop {
        let job = qget<Job>();
        guard job.n >= 0 else { break; }
        var acc: i32 = 0;
        for i in 0..job.n { acc += i; }
        qput(Result { sum: acc });
    }
}

fn main() {
    qput(Job { n: 10 });
    qput(Job { n: 20 });
    qput(Job { n: -1 });
    qput(Job { n: -1 });

    let a = thread_spawn(worker);
    let b = thread_spawn(worker);
    if !thread_wait(a) || !thread_wait(b) {
        write_stdout("FAIL threads\n");
        exit(1);
    }

    let r1 = qget<Result>();
    let r2 = qget<Result>();
    let ok = (r1.sum == 45 && r2.sum == 190) ||
             (r1.sum == 190 && r2.sum == 45);
    if !ok {
        write_stdout("FAIL results\n");
        exit(1);
    }
    write_stdout("ok app-threads\n");
}
