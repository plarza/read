//! The Kindle's aza sign-in, and the Read node at read.aza.network that keeps the books' files.
//!
//! A Kindle has no aza app, so it signs in the way a Mac does (protocol section 7, from another machine): the Read
//! node hosts its certificate request, the Kindle shows the QR code, the aza app on the phone approves it and posts
//! the certificate back to the node, and the Kindle collects it. The client is kept sealed under a key that lives on
//! the Kindle's own storage, apart from the USB drive.

use std::path::{Path, PathBuf};
use std::time::Duration;

use anyhow::{Context, Result, anyhow, bail};
use aza::client::Client;
use aza::saved::StorageKey;
use base64::Engine;
use base64::engine::general_purpose::STANDARD as B64;
use serde::Deserialize;
use serde_json::json;

pub const APP: &str = "read.aza.network";
const SCOPES: &[&str] = &["sign-in", "read", "write"];

/// Where the Kindle keeps what it knows: the sealed client and the sync state (`state`), and the key that opens the
/// client (`keys`, off the USB drive).
pub struct Dirs {
    pub state: PathBuf,
    pub keys: PathBuf,
}

impl Dirs {
    fn key(&self) -> Result<StorageKey> {
        let path = self.keys.join("storage-key");
        if let Ok(bytes) = std::fs::read(&path) {
            return StorageKey::from_bytes(&bytes).ok_or_else(|| anyhow!("the storage key is damaged"));
        }
        let key = StorageKey::generate();
        std::fs::create_dir_all(&self.keys)?;
        write_private(&path, key.bytes())?;
        Ok(key)
    }

    pub fn load(&self, name: &str) -> Result<Option<Client>> {
        let Ok(sealed) = std::fs::read(self.state.join(name)) else { return Ok(None) };
        Ok(Some(Client::open(&sealed, &self.key()?).map_err(|e| anyhow!("{e}"))?))
    }

    pub fn save(&self, name: &str, client: &Client) -> Result<()> {
        std::fs::create_dir_all(&self.state)?;
        write_private(&self.state.join(name), &client.seal(&self.key()?))
    }

    pub fn forget(&self) {
        for name in ["client", "pending", "node-token", "state.json"] {
            let _ = std::fs::remove_file(self.state.join(name));
        }
    }
}

fn write_private(path: &Path, bytes: &[u8]) -> Result<()> {
    let tmp = path.with_extension("tmp");
    std::fs::write(&tmp, bytes)?;
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        std::fs::set_permissions(&tmp, std::fs::Permissions::from_mode(0o600))?;
    }
    std::fs::rename(&tmp, path)?;
    Ok(())
}

pub fn http() -> reqwest::Client {
    reqwest::Client::builder()
        .connect_timeout(Duration::from_secs(16))
        .timeout(Duration::from_secs(128))
        .build()
        .expect("the TLS backend loads")
}

fn base() -> String {
    std::env::var("READ_NODE").unwrap_or_else(|_| format!("https://{APP}"))
}

/// Starts signing in: the request is hosted on the Read node, and its QR code payload returned.
pub async fn start(dirs: &Dirs, label: &str) -> Result<String> {
    let (client, request) =
        Client::with_label(APP, SCOPES, &format!("https://{APP}/aza"), Some(label)).map_err(|e| anyhow!("{e}"))?;
    let answer = http()
        .post(format!("{}/aza/request", base()))
        .json(&json!({"approve": request.approve_url()}))
        .send()
        .await?;
    if !answer.status().is_success() {
        bail!("the Read node didn't take the request ({})", answer.status());
    }
    #[derive(Deserialize)]
    struct Hosted {
        qr: String,
    }
    let hosted: Hosted = answer.json().await?;
    dirs.save("pending", &client)?;
    Ok(hosted.qr)
}

/// Waits up to ten minutes for the aza app to approve the pending request. Returns the identity.
pub async fn finish(dirs: &Dirs) -> Result<String> {
    let mut client = dirs.load("pending")?.ok_or_else(|| anyhow!("no sign-in is waiting"))?;
    let poll = format!("{}/aza/certificate/{}", base(), hex::encode(client.fingerprint()));
    let until = std::time::Instant::now() + Duration::from_secs(600);
    while std::time::Instant::now() < until {
        if let Ok(answer) = http().get(&poll).send().await {
            if answer.status() == reqwest::StatusCode::OK {
                #[derive(Deserialize)]
                struct Answer {
                    url: String,
                }
                let url = answer.json::<Answer>().await?.url;
                client.receive_certificate_url(&url).await.map_err(|e| anyhow!("{e}"))?;
                dirs.save("client", &client)?;
                let _ = std::fs::remove_file(dirs.state.join("pending"));
                return Ok(hex::encode(client.identity().map_err(|e| anyhow!("{e}"))?));
            }
        }
        tokio::time::sleep(Duration::from_secs(2)).await;
    }
    bail!("the aza app didn't approve the Kindle in ten minutes")
}

/// The Read node, signed in as the client's account.
pub struct ReadNode {
    token: String,
    http: reqwest::Client,
    /// How far the Read node's clock is ahead of the Kindle's, in milliseconds.
    pub skew: i64,
}

impl ReadNode {
    pub async fn open(dirs: &Dirs, client: &Client, identity: &str) -> Result<ReadNode> {
        let http = http();
        let saved = dirs.state.join("node-token");
        if let Ok(text) = std::fs::read_to_string(&saved) {
            let parts: Vec<&str> = text.split(' ').collect();
            if parts.len() == 3 && parts[0] == identity {
                if let Ok(expires) = parts[2].trim().parse::<f64>() {
                    if expires > (crate::book::now() / 1000) as f64 + 86400.0 {
                        let mut node = ReadNode { token: parts[1].to_string(), http, skew: 0 };
                        node.skew = node.clock().await.unwrap_or(0);
                        return Ok(node);
                    }
                }
            }
        }
        #[derive(Deserialize)]
        struct Challenge {
            challenge: String,
        }
        let answer = http.get(format!("{}/v1/challenge", base())).send().await?;
        let skew = skew_of(&answer);
        let challenge = check(answer).await?.json::<Challenge>().await?.challenge;
        let bytes: [u8; 32] =
            B64.decode(&challenge)?.try_into().map_err(|_| anyhow!("the Read node sent a challenge that isn't one"))?;
        let (cert, proof) = client.sign_in(&bytes).map_err(|e| anyhow!("{e}"))?;
        let body = json!({"certificate": B64.encode(cert.to_bytes()), "proof": B64.encode(proof), "challenge": challenge});
        #[derive(Deserialize)]
        struct Session {
            token: String,
            expires: f64,
        }
        let session: Session =
            check(http.post(format!("{}/v1/session", base())).json(&body).send().await?).await?.json().await?;
        write_private(&saved, format!("{identity} {} {}", session.token, session.expires).as_bytes())?;
        Ok(ReadNode { token: session.token, http, skew })
    }

    async fn clock(&self) -> Result<i64> {
        let answer = self.http.get(format!("{}/healthz", base())).send().await?;
        Ok(skew_of(&answer))
    }

    /// Every file held for the account, with its size.
    pub async fn list(&self) -> Result<std::collections::HashMap<String, i64>> {
        #[derive(Deserialize)]
        struct File {
            hash: String,
            size: i64,
        }
        #[derive(Deserialize)]
        struct Answer {
            files: Vec<File>,
        }
        let answer: Answer =
            check(self.http.get(format!("{}/v1/files", base())).bearer_auth(&self.token).send().await?).await?.json().await?;
        Ok(answer.files.into_iter().map(|f| (f.hash, f.size)).collect())
    }

    /// Downloads a file to `to`, which only appears once all of it has arrived and matches its hash.
    pub async fn download(&self, hash: &str, to: &Path) -> Result<()> {
        use sha2::Digest;
        use tokio::io::AsyncWriteExt;
        let mut answer =
            check(self.http.get(format!("{}/v1/files/{hash}", base())).bearer_auth(&self.token).send().await?).await?;
        let part = to.with_extension("part");
        let mut file = tokio::fs::File::create(&part).await?;
        let mut digest = sha2::Sha256::new();
        while let Some(chunk) = answer.chunk().await? {
            digest.update(&chunk);
            file.write_all(&chunk).await?;
        }
        file.flush().await?;
        drop(file);
        if hex::encode(digest.finalize()) != hash {
            let _ = std::fs::remove_file(&part);
            bail!("a downloaded book didn't match its name");
        }
        std::fs::rename(&part, to).context("keeping a downloaded book")?;
        Ok(())
    }
}

/// The server's clock less ours, from its `Date` header (to the second).
fn skew_of(answer: &reqwest::Response) -> i64 {
    let Some(date) = answer.headers().get(reqwest::header::DATE).and_then(|d| d.to_str().ok()) else { return 0 };
    match httpdate(date) {
        Some(server) => server * 1000 - crate::book::now(),
        None => 0,
    }
}

/// `Tue, 09 Dec 2026 03:04:05 GMT` as seconds since 1970.
fn httpdate(s: &str) -> Option<i64> {
    let p: Vec<&str> = s.split_whitespace().collect();
    if p.len() != 6 {
        return None;
    }
    let day: i64 = p[1].parse().ok()?;
    let month = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"].iter().position(|m| *m == p[2])? as i64 + 1;
    let year: i64 = p[3].parse().ok()?;
    let t: Vec<i64> = p[4].split(':').filter_map(|x| x.parse().ok()).collect();
    if t.len() != 3 {
        return None;
    }
    // Days from civil (Howard Hinnant's algorithm).
    let y = if month <= 2 { year - 1 } else { year };
    let era = y.div_euclid(400);
    let yoe = y - era * 400;
    let mp = (month + 9) % 12;
    let doy = (153 * mp + 2) / 5 + day - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    let days = era * 146097 + doe - 719468;
    Some(days * 86400 + t[0] * 3600 + t[1] * 60 + t[2])
}

async fn check(answer: reqwest::Response) -> Result<reqwest::Response> {
    let status = answer.status();
    if status.is_success() {
        return Ok(answer);
    }
    #[derive(Deserialize)]
    struct Problem {
        error: String,
    }
    let text = answer.text().await.unwrap_or_default();
    let message = serde_json::from_str::<Problem>(&text).map(|p| p.error).unwrap_or_else(|_| format!("the Read node answered {status}"));
    Err(anyhow!("{message} (status: {})", status.as_u16()))
}

#[cfg(test)]
mod tests {
    #[test]
    fn reads_http_dates() {
        assert_eq!(super::httpdate("Thu, 01 Jan 1970 00:00:00 GMT"), Some(0));
        assert_eq!(super::httpdate("Wed, 09 Dec 2026 03:04:05 GMT"), Some(1796785445));
    }
}
