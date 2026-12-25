//! The Kindle's aza sign-in.
//!
//! A Kindle has no aza app, so it signs in the way a Mac does (protocol section 7, from another machine):
//! read.aza.network hosts its certificate request, the Kindle shows the QR code, the aza app on the phone approves it and posts
//! the certificate back there, and the Kindle collects it. The client is kept sealed under a key that lives on
//! the Kindle's own storage, apart from the USB drive.

use std::path::{Path, PathBuf};
use std::time::Duration;

use anyhow::{Result, anyhow, bail};
use aza::client::Client;
use aza::saved::StorageKey;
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
        for name in ["client", "pending", "node-token", "kindle.json"] {
            let _ = std::fs::remove_file(self.state.join(name));
        }
        // The library belongs to the account that was signed in; the books stay on the Kindle.
        let _ = std::fs::remove_dir_all(self.state.join("library"));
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

/// Starts signing in: the request is hosted at read.aza.network, and its QR code payload returned.
pub async fn start(dirs: &Dirs, label: &str) -> Result<String> {
    let (client, request) =
        Client::with_label(APP, SCOPES, &format!("https://{APP}/aza"), Some(label)).map_err(|e| anyhow!("{e}"))?;
    let answer = http()
        .post(format!("{}/aza/request", base()))
        .json(&json!({"approve": request.approve_url()}))
        .send()
        .await?;
    if !answer.status().is_success() {
        bail!("read.aza.network didn't take the request ({})", answer.status());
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
