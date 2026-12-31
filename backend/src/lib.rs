use tokio::{
    io::{AsyncReadExt, AsyncWriteExt},
    net::UnixStream,
    time::{timeout, Duration},
};

/// Send one command to overworldd over its Unix socket (see docs/protocol.md).
pub async fn rpc(socket: &str, line: String) -> Result<String, &'static str> {
    // The C parser treats newline as the end of a request and NUL as the
    // end of a string. Reject both inside user-supplied console commands.
    if line.len() > 1022 || line.contains(['\n', '\r', '\0']) {
        return Err("Invalid command");
    }
    let request = async {
        let mut stream = UnixStream::connect(socket).await?;
        stream.write_all(format!("{line}\n").as_bytes()).await?;
        let mut data = Vec::new();
        // The supervisor closes after replying. Read through EOF with a
        // bound large enough for the OK header and the 16 KiB console tail.
        stream.take(16388).read_to_end(&mut data).await?;
        Ok::<_, std::io::Error>(String::from_utf8_lossy(&data).into_owned())
    };
    // A timeout can happen after the supervisor has already acted. Check
    // STATUS before retrying a command that might have side effects.
    let data = timeout(Duration::from_secs(2), request)
        .await
        .map_err(|_| "Timeout")?
        .map_err(|_| "Supervisor unavailable")?;
    if let Some(log) = data.strip_prefix("OK\n") {
        Ok(log.into())
    } else if let Some(status) = data.strip_prefix("OK ") {
        Ok(status.trim().into())
    } else {
        Err("Supervisor rejected request. Check server state.")
    }
}

#[tokio::test]
async fn rejects_multiline() {
    assert_eq!(
        rpc("", "SEND a 25565 hello\nSTOP a 25565".into()).await,
        Err("Invalid command")
    );
}
