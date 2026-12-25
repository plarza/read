use aza_build::{App, Apple};

fn main() -> std::process::ExitCode {
    App { package: "read-library", apple: Some(Apple { out: "Apple", mac: true, ..Apple::default() }), web: None }.run()
}
