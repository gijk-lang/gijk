# Case study 1: a parser of a C program, written in Gijk

[darkhttpd](https://github.com/emikulic/darkhttpd) is a small web server in one C file of about 3,250 lines. It reads requests that
strangers send, and in C that is the kind of code where one wrong index can become a security hole. This page replaces the part that
reads the requests with Gijk, leaves the rest in C, and compares both. It shows every result, also where C wins.

## What changed

Six functions left `darkhttpd.c`: `parse_request`, `parse_field`, `parse_range_field`, `urldecode`, `normalize_path` and
`make_safe_url`. [`request.gijk`](../examples/darkhttpd/request.gijk) does their work. It gets the bytes of the request and gives back
the places of the parts. It makes no memory of its own and has no `@trusted` function.
[`glue.h`](../examples/darkhttpd/glue.h) is C. It calls the functions through the header that `gijk build --lib` makes, and copies
the parts into the struct of the server. Nothing else in darkhttpd changed.

## Run it yourself

You need Linux, `gijk`, clang 18 or newer, git, make and Python 3. The script gets darkhttpd at one fixed commit.

```sh
cd examples/darkhttpd
./run.sh build
./run.sh tests
./run.sh compare
./run.sh fuzz 60
./run.sh speed
./run.sh size
```

`tests` does not run as root, because the tests of darkhttpd refuse that. `./run.sh fuzz 86400` runs for a day.

## Results

Measured on 25 December 2026 on a shared cloud machine (Intel Xeon at 2.1 GHz, 4 cores, Ubuntu 24.04) with clang 18 at `-O2`.
All checks of Gijk were on.

| What | C | Gijk | Better |
| --- | --- | --- | --- |
| Tests of darkhttpd, unchanged but for one group (see below) | pass | pass | same |
| 1,000,000 random requests, both parsers | | no difference | same |
| Small request, for each one | 475 ns (466 to 568) | 249 ns (247 to 254) | Gijk |
| Request of a browser, 578 bytes | 2,046 ns (2,034 to 2,078) | 2,333 ns (2,302 to 2,381) | **C** |
| Size of the server, after `strip` | 52,192 bytes | 60,408 bytes | **C** |
| Memory that starts as zero (`.bss`) | 400 bytes | 66,336 bytes | **C** |
| Lines of code, without comments and empty lines | 199 | 252, and 43 of C glue | **C** |

- **Tests.** 19 of 20 groups, with 189 tests over the network, built with ASan and UBSan. The last group binds to an IPv6 address. That
  machine has no IPv6, so this group was left out there, for both versions. The workflow `Case study` on GitHub runs all of them.
- **Speed.** Medians of 31 rounds with 20,000 requests each. The time includes the memory that the server takes and gives back for
  each request, which is the same for both. Next to the network and the files, the difference is far too small to notice.
- **Fuzzing.** libFuzzer changes requests and stops at the first one that the two parsers read differently, or that uses memory wrongly.
  A first run read 32 million requests in 17 minutes and
  found nothing, before the machine stopped it. The 24 hours that the plan asks for **have not run yet**.
  They will be 5 machines of GitHub with 5 hours each and different seeds, together 25 hours, and not one machine for a whole day. Their
  result comes here.

## What Gijk was good for

- An index that is wrong stops the program with a message. In C it reads other memory. The original has such a place: for a request of
  `GET /` and spaces up to the very end, `parse_request` reads one byte after its memory, and ASan shows it. The server never gets
  there, because it only parses requests that end with an empty line. So this is a trap for the next change, and not a hole today.
- The type of `safe_url` says that there may be no address. In C, everybody must remember to look for `NULL`.
- The header with its rules came from the compiler, and C could call it without more work.

The fuzzer also found a mistake of the first version in Gijk. A request with a zero byte in the middle of a header was read
differently, because text in C ends there. That was wrong logic, and no language prevents that. Comparing with the original did.

## What was hard

- **Gijk cannot read a text byte by byte yet.** Requests need not be UTF-8, so the parser works on bytes, and `"close"` had to be
  written as `[99, 108, 111, 115, 101]`. This is the ugliest part of the code, and most of what makes it longer.
- **Constants cannot be lists yet**, so each of these words is a small function.
- The C side wants texts that end with a zero byte, in memory that it frees itself. This is why there are 43 lines of glue.

DECISIONS.md has the first two under "Later".
