//! `read-data` for Swift, in one library with aza-sync, aza-store and AzaKit.

use std::path::Path;
use std::sync::Arc;

use aza_sync_swift::SyncCore;
use read_data::{Place, import, place};

pub use {aza_kit, aza_store_swift, aza_sync_swift};

uniffi::setup_scaffolding!("read_library");

#[derive(Debug, thiserror::Error, uniffi::Error)]
#[uniffi::export(Display)]
pub enum DataError {
    #[error("{message}")]
    Failed { message: String },
}

impl From<read_data::Error> for DataError {
    fn from(e: read_data::Error) -> Self {
        DataError::Failed { message: e.to_string() }
    }
}

/// Read's library, open.
#[derive(uniffi::Object)]
pub struct ReadData(aza_sync::Sync);

#[uniffi::export(async_runtime = "tokio")]
impl ReadData {
    /// `folder` nil keeps it in memory, for previews.
    #[uniffi::constructor]
    pub fn new(folder: Option<String>) -> Result<Arc<Self>, DataError> {
        Ok(Arc::new(ReadData(read_data::open(folder.as_deref().map(Path::new), read_data::Fetch::Always)?)))
    }

    /// The engine, for `AzaSync(core:)`.
    pub fn sync(&self) -> Arc<SyncCore> {
        SyncCore::of(self.0.clone())
    }

    /// This device's name in `places`.
    pub async fn device(&self) -> Result<String, DataError> {
        Ok(read_data::device(&self.0).await?)
    }

    /// Takes in what Read kept before: the account's old items as they're met, and once what's in its folder here. Before
    /// connecting.
    pub async fn import_old(&self, folder: String) -> Result<bool, DataError> {
        self.0.importer(import::item).await?;
        Ok(self.0.import_local("before-sync", move |out| import::local(Path::new(&folder), out)).await?)
    }

    /// Gives the account the books and covers in that folder.
    pub async fn bring_files(&self, folder: String) -> Result<u32, DataError> {
        Ok(read_data::bring_files(&self.0, Path::new(&folder)).await? as u32)
    }
}

/// A device's place in a book, as `places` keeps it.
#[derive(Clone, uniffi::Record)]
pub struct PlaceRecord {
    pub json: String,
}

/// Which of a book's places stands, by its position in the list. Ones that can't be read don't count.
#[uniffi::export]
pub fn place_shown(all: Vec<PlaceRecord>) -> Option<u32> {
    let read: Vec<(u32, Place)> = (0..).zip(&all).filter_map(|(k, p)| Some((k, Place::from_json(&p.json)?))).collect();
    let places: Vec<Place> = read.iter().map(|(_, p)| p.clone()).collect();
    place::shown(&places).map(|k| read[k].0)
}

/// The place to write here, on from all the others: JSON.
#[uniffi::export]
pub fn place_next(anchor: String, progress: f64, chapter: Option<String>, now: i64, all: Vec<PlaceRecord>) -> String {
    let all: Vec<Place> = all.iter().filter_map(|p| Place::from_json(&p.json)).collect();
    Place::next(anchor, progress, chapter, now, &all).json()
}
