//! A second fake realm, and a second client, that share no code with wrathblood: `tools/check cross` lets each of
//! them talk to the other side of ours. Both speak through WrathPlus's crates. No game rules, no game data.
//!
//!     fakerealm serve <auth_port> <units> <moves/s> <values/s>    logon, realm list, one character for each account,
//!                                                                 then so many packets a second
//!     fakerealm bare  <auth_port> <sessions> <seconds>            clients BENCH0 and on, password BENCH
//!
//! Built with Rust 1.98.1: `cargo build --release` in this folder fetches WrathPlus at the commit that
//! Cargo.toml names. `tools/check` finds it in `target/release` there, or where FAKEREALM says. It reads its own
//! memory with a call that only macOS has.
//!
//! `wrathblood realm` is the fake realm for everything else.
use num_bigint::{BigInt, Sign};
use sha1::{Digest, Sha1};
use std::collections::HashMap;
use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream};
use std::sync::{
    atomic::{AtomicU64, Ordering::Relaxed},
    Arc, Mutex,
};
use std::time::{Duration, Instant};
use wrathplus_srp::{
    password_verifier, wrath_header::HeaderCrypto, NormalizedString, GENERATOR, LARGE_SAFE_PRIME_LITTLE_ENDIAN as N,
};

type Res<T> = Result<T, Box<dyn std::error::Error + Send + Sync>>;
type Keys = Arc<Mutex<HashMap<String, [u8; 40]>>>;
fn sha(p: &[&[u8]]) -> [u8; 20] {
    let mut h = Sha1::new();
    for x in p {
        h.update(x);
    }
    h.finalize().into()
}
fn le(b: &[u8]) -> BigInt {
    BigInt::from_bytes_le(Sign::Plus, b)
}
fn pad(x: &BigInt) -> [u8; 32] {
    let v = x.to_bytes_le().1;
    let mut o = [0; 32];
    o[..v.len()].copy_from_slice(&v);
    o
}
fn exact<const K: usize>(s: &mut TcpStream) -> Res<[u8; K]> {
    let mut b = [0; K];
    s.read_exact(&mut b)?;
    Ok(b)
}

fn auth(mut s: TcpStream, keys: Keys, world: String) -> Res<()> {
    let h: [u8; 4] = exact(&mut s)?;
    let mut body = vec![0; u16::from_le_bytes([h[2], h[3]]) as usize];
    s.read_exact(&mut body)?;
    let user = String::from_utf8(body[30..].to_vec())?;
    let (salt, n) = ([0x81u8; 32], le(&N));
    let v = le(&password_verifier(
        &NormalizedString::new(&user).map_err(|e| format!("{e:?}"))?,
        &NormalizedString::new("BENCH").map_err(|e| format!("{e:?}"))?,
        &salt,
    ));
    let mut b = 0x1234_5678u64;
    let (bb, bk) = loop {
        b = b.wrapping_mul(6364136223846793005).wrapping_add(user.len() as u64 | 1);
        let e = le(&b.to_le_bytes().repeat(4));
        let k = pad(&((BigInt::from(3) * &v + BigInt::from(GENERATOR).modpow(&e, &n)) % &n));
        if k[31] != 0 {
            break (e, k);
        }
    };
    let mut r = vec![0u8, 0, 0];
    r.extend(bk);
    r.extend([1, GENERATOR, 32]);
    r.extend(N);
    r.extend(salt);
    r.extend([0; 16]);
    r.push(0);
    s.write_all(&r)?;
    let p: [u8; 75] = exact(&mut s)?;
    let (a, m1) = (&p[1..33], &p[33..53]);
    let ss = pad(&(le(a) * v.modpow(&le(&sha(&[a, &bk])), &n)).modpow(&bb, &n));
    let half = |o: usize| sha(&[&ss.iter().skip(o).step_by(2).copied().collect::<Vec<u8>>()]);
    let (e, o) = (half(0), half(1));
    let mut key = [0u8; 40];
    for i in 0..20 {
        key[2 * i] = e[i];
        key[2 * i + 1] = o[i];
    }
    keys.lock().unwrap().insert(user, key);
    let mut r = vec![1u8, 0];
    r.extend(sha(&[a, m1, &key]));
    r.extend([0; 10]);
    s.write_all(&r)?;
    while let Ok(_q) = exact::<5>(&mut s) {
        let mut f = vec![0u8; 4];
        f.extend(1u16.to_le_bytes());
        f.extend([1, 0, 0]);
        f.extend(b"Bench\0");
        f.extend(world.as_bytes());
        f.push(0);
        f.extend(1f32.to_le_bytes());
        f.extend([1, 1, 1]);
        f.extend(0x10u16.to_le_bytes());
        let mut r = vec![0x10u8];
        r.extend((f.len() as u16).to_le_bytes());
        r.extend(f);
        s.write_all(&r)?;
    }
    Ok(())
}
fn packed(g: u64, o: &mut Vec<u8>) {
    let b = g.to_le_bytes();
    let at = o.len();
    o.push(0);
    for i in 0..8 {
        if b[i] != 0 {
            o[at] |= 1 << i;
            o.push(b[i]);
        }
    }
}
fn f(o: &mut Vec<u8>, v: &[f32]) {
    for x in v {
        o.extend(x.to_le_bytes());
    }
}
/// One CREATE2 for a living object at (x, y, 0), `me` for the player's own.
fn create(g: u64, me: bool, x: f32, y: f32) -> Vec<u8> {
    let mut b = 1u32.to_le_bytes().to_vec();
    b.push(3);
    packed(g, &mut b);
    b.push(if me { 4 } else { 3 });
    b.extend((0x20u16 | me as u16).to_le_bytes());
    b.extend([0; 6]);
    b.extend(0u32.to_le_bytes());
    f(&mut b, &[x, y, 0.0, 0.0]);
    b.extend(0u32.to_le_bytes());
    f(&mut b, &[2.5, 7.0, 4.5, 4.7, 2.5, 7.0, 4.5, 3.14, 3.14]);
    let v: [(usize, u32); 12] = [
        (0, g as u32),
        (1, (g >> 32) as u32),
        (2, if me { 0x19 } else { 9 }),
        (3, if me { 0 } else { 299 }),
        (4, 1f32.to_bits()),
        (23, 0x0100_0101),
        (24, 100),
        (32, 100),
        (54, 1),
        (55, if me { 1 } else { 14 }),
        (67, 49),
        (68, 49),
    ];
    let mut m = [0u32; 3];
    for (i, _) in v {
        m[i / 32] |= 1 << (i % 32);
    }
    b.push(3);
    for w in m {
        b.extend(w.to_le_bytes());
    }
    for (_, x) in v {
        b.extend(x.to_le_bytes());
    }
    b
}
fn world(mut s: TcpStream, keys: Keys, units: u64, moves: u64, values: u64, sent: Arc<AtomicU64>) -> Res<()> {
    s.set_nodelay(true)?;
    let mut ch = 1u32.to_le_bytes().to_vec();
    ch.extend(7u32.to_le_bytes());
    ch.extend([0; 32]);
    let mut w = 42u16.to_be_bytes().to_vec();
    w.extend(0x1ecu16.to_le_bytes());
    w.extend(ch);
    s.write_all(&w)?;
    let h: [u8; 6] = exact(&mut s)?;
    let mut body = vec![0; u16::from_be_bytes([h[0], h[1]]) as usize - 4];
    s.read_exact(&mut body)?;
    let user = String::from_utf8(body[8..].iter().take_while(|b| **b != 0).copied().collect())?;
    let key = *keys.lock().unwrap().get(&user).ok_or("no key")?;
    let id = user.bytes().fold(7u64, |a, b| a * 31 + b as u64) & 0xff_ffff;
    let (mut dec, mut enc) = HeaderCrypto::from_session_key(key).split(); // the client's halves, used from the other end
    let mut rd = s.try_clone()?;
    let out = Arc::new(Mutex::new(()));
    let mut put = {
        let sent = sent.clone();
        move |op: u16, b: &[u8]| -> Res<()> {
            let _g = out.lock().unwrap();
            let mut h = ((b.len() + 2) as u16).to_be_bytes().to_vec();
            h.extend(op.to_le_bytes());
            enc.decrypt(&mut h);
            h.extend(b);
            s.write_all(&h)?;
            sent.fetch_add(1, Relaxed);
            Ok(())
        }
    };
    let mut a = vec![12u8];
    a.extend([0; 9]);
    a.push(2);
    put(0x1ee, &a)?;
    let mut get = move || -> Res<(u32, Vec<u8>)> {
        let mut h: [u8; 6] = exact(&mut rd)?;
        dec.encrypt(&mut h);
        let mut b = vec![0; u16::from_be_bytes([h[0], h[1]]) as usize - 4];
        rd.read_exact(&mut b)?;
        Ok((u32::from_le_bytes(h[2..6].try_into()?), b))
    };
    let guid = id + 1;
    loop {
        let (op, b) = get()?;
        match op {
            0x37 => {
                let mut e = vec![1u8];
                e.extend(guid.to_le_bytes());
                e.extend(b"Bench\0");
                e.extend([1, 1, 0, 1, 1, 1, 1, 1, 1]);
                e.extend(12u32.to_le_bytes());
                e.extend(0u32.to_le_bytes());
                f(&mut e, &[0.0, 0.0, 0.0]);
                e.extend([0; 12]);
                e.push(0);
                e.extend([0; 12]);
                e.extend([0; 23 * 9]);
                put(0x3b, &e)?;
            }
            0x3d => break,
            0x1dc => put(0x1dd, &b[..4])?,
            _ => {}
        }
    }
    let mut v = 0u32.to_le_bytes().to_vec();
    f(&mut v, &[0.0, 0.0, 0.0, 0.0]);
    put(0x236, &v)?;
    let mut t = 0u32.to_le_bytes().to_vec();
    f(&mut t, &[0.01666667]);
    t.extend([0; 4]);
    put(0x42, &t)?;
    put(0xa9, &create(guid, true, 0.0, 0.0))?;
    let unit = |i: u64| 0xF130_0001_2B00_0000u64 | (i + 1);
    for i in 0..units {
        let a = i as f32;
        put(
            0xa9,
            &create(unit(i), false, 10.0 + (a * 7.3) % 60.0, (a * 3.1) % 60.0 - 30.0),
        )?;
    }
    std::thread::spawn(move || while get().is_ok() {}); // a real benchmark logs these with receipt times
    let (t0, mut m, mut k, mut n) = (Instant::now(), 0u64, 0u64, 0u32);
    loop {
        std::thread::sleep(Duration::from_millis(50));
        let el = t0.elapsed().as_secs_f64();
        while (m as f64) < el * moves as f64 {
            let mut b = vec![];
            packed(unit(m % units.max(1)), &mut b);
            b.push(0);
            f(&mut b, &[10.0, 0.0, 0.0]);
            b.extend((m as u32).to_le_bytes());
            b.push(0);
            b.extend(0u32.to_le_bytes());
            b.extend(1500u32.to_le_bytes());
            b.extend(1u32.to_le_bytes());
            f(&mut b, &[10.0 + (m % 9) as f32, 3.0, 0.0]);
            put(0xdd, &b)?;
            m += 1;
        }
        while (k as f64) < el * values as f64 {
            let mut b = 1u32.to_le_bytes().to_vec();
            b.push(0);
            packed(unit(k % units.max(1)), &mut b);
            b.push(1);
            b.extend((1u32 << 24).to_le_bytes());
            b.extend((50 + (k % 50) as u32).to_le_bytes());
            put(0xa9, &b)?;
            k += 1;
        }
        if el > n as f64 * 10.0 {
            put(0x390, &n.to_le_bytes())?;
            n += 1;
        }
    }
}
fn usage() -> (f64, f64) {
    unsafe {
        let mut i: libc::rusage_info_v4 = std::mem::zeroed();
        libc::proc_pid_rusage(libc::getpid(), 4, &mut i as *mut _ as *mut _);
        let mut r: libc::rusage = std::mem::zeroed();
        libc::getrusage(libc::RUSAGE_SELF, &mut r);
        let s = |t: libc::timeval| t.tv_sec as f64 + t.tv_usec as f64 / 1e6;
        (s(r.ru_utime) + s(r.ru_stime), i.ri_phys_footprint as f64 / 1048576.0)
    }
}
fn bare(port: &str, i: usize, end: Instant, n: Arc<AtomicU64>, bad: Arc<AtomicU64>, up: Arc<AtomicU64>) -> Res<()> {
    use wrathplus_protocol::{wrath_auth, wrath_events::*, wrath_world::WrathWorldSession};
    let user = format!("BENCH{i}");
    let l = wrath_auth::logon(&format!("127.0.0.1:{port}"), &user, "BENCH")?;
    let mut s = WrathWorldSession::connect(l.realms[0].address.as_str(), &user, l.session_key, 1)?;
    let c = s.enumerate_characters()?;
    s.begin_player_login(c[0].guid)?;
    up.fetch_add(1, Relaxed);
    let mut a = WrathEventAdapter::new();
    let t0 = Instant::now();
    while Instant::now() < end {
        let Ok(p) = s.recv_raw() else { break };
        n.fetch_add(1, Relaxed);
        match a.dispatch_packet(&p, t0.elapsed().as_millis() as u32) {
            Ok(WrathDispatch::Handled { replies, .. }) => {
                for r in replies {
                    s.send_raw(r.opcode, &r.body)?;
                }
            }
            _ => {
                bad.fetch_add(1, Relaxed);
            }
        }
    }
    Ok(())
}
fn main() -> Res<()> {
    let a: Vec<String> = std::env::args().collect();
    let num = |i: usize| a[i].parse::<u64>().unwrap();
    if a[1] == "serve" {
        let keys: Keys = Default::default();
        let sent = Arc::new(AtomicU64::new(0));
        let w = TcpListener::bind("127.0.0.1:0")?;
        let at = w.local_addr()?.to_string();
        let l = TcpListener::bind(("127.0.0.1", num(2) as u16))?;
        let k = keys.clone();
        std::thread::spawn(move || {
            for s in l.incoming().flatten() {
                let (k, at) = (k.clone(), at.clone());
                std::thread::spawn(move || {
                    if let Err(e) = auth(s, k, at) {
                        eprintln!("auth: {e}")
                    }
                });
            }
        });
        for s in w.incoming().flatten() {
            let (k, sent, u, m, v) = (keys.clone(), sent.clone(), num(3), num(4), num(5));
            std::thread::Builder::new().stack_size(256 << 10).spawn(move || {
                let _ = world(s, k, u, m, v, sent);
            })?;
        }
    } else {
        let (n, bad, up) = (
            Arc::new(AtomicU64::new(0)),
            Arc::new(AtomicU64::new(0)),
            Arc::new(AtomicU64::new(0)),
        );
        let count = num(3) as usize;
        let end = Instant::now() + Duration::from_secs(num(4));
        let t = Instant::now();
        let mut hs = vec![];
        for i in 0..count {
            let (p, n, bad, up) = (a[2].clone(), n.clone(), bad.clone(), up.clone());
            std::thread::sleep(Duration::from_millis(3));
            hs.push(std::thread::spawn(move || {
                if let Err(e) = bare(&p, i, end, n, bad, up) {
                    eprintln!("bare {i}: {e:?}")
                }
            }));
        }
        std::thread::sleep(Duration::from_secs(3));
        let (c0, _) = usage();
        let (t0, n0) = (t.elapsed().as_secs_f64(), n.load(Relaxed));
        std::thread::sleep((end - Instant::now()).saturating_sub(Duration::from_millis(500)));
        let (c1, m) = usage();
        let (dt, dn) = (t.elapsed().as_secs_f64() - t0, n.load(Relaxed) - n0);
        println!("sessions={count} in_world={} pkts/s={:.0} not_handled={} cpu={:.2}% of a core ({:.4}% per session) footprint={m:.1} MiB ({:.0} KiB per session)", up.load(Relaxed), dn as f64 / dt, bad.load(Relaxed), (c1 - c0) / dt * 100.0, (c1 - c0) / dt * 100.0 / count as f64, m * 1024.0 / count as f64);
        for h in hs {
            let _ = h.join();
        }
    }
    Ok(())
}
