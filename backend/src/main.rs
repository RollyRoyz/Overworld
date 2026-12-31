use axum::{
    extract::{ws::Message, Path, State, WebSocketUpgrade},
    http::{HeaderMap, StatusCode},
    response::Response,
    routing::{get, post},
    Json, Router,
};
use overworld::rpc;
use serde::Deserialize;
use serde_json::{json, Value};
use sqlx::PgPool;
use std::{env, sync::Arc, time::Duration};
use subtle::ConstantTimeEq;
use tower_http::services::ServeDir;

type Error = (StatusCode, &'static str);
type App = Arc<Config>;
struct Config {
    pool: PgPool,
    socket: String,
    admin: String,
    friend: String,
}
const DENIED: Error = (StatusCode::UNAUTHORIZED, "Invalid access key");
const FORBIDDEN: Error = (StatusCode::FORBIDDEN, "Administrator access required");
const DB: Error = (StatusCode::SERVICE_UNAVAILABLE, "Registry unavailable");

impl Config {
    // Ok(true) is an admin, Ok(false) is a friend. Invalid keys return Err.
    fn role(&self, token: &str) -> Result<bool, Error> {
        if self.admin.as_bytes().ct_eq(token.as_bytes()).into() {
            Ok(true)
        } else if !self.friend.is_empty()
            && bool::from(self.friend.as_bytes().ct_eq(token.as_bytes()))
        {
            Ok(false)
        } else {
            Err(DENIED)
        }
    }
    fn authorize(&self, h: &HeaderMap) -> Result<bool, Error> {
        self.role(
            h.get("authorization")
                .and_then(|v| v.to_str().ok())
                .and_then(|v| v.strip_prefix("Bearer "))
                .ok_or(DENIED)?,
        )
    }
    async fn lookup(&self, name: &str) -> Result<(i32, i32), Error> {
        sqlx::query_as("SELECT port,heap FROM servers WHERE name=$1")
            .bind(name)
            .fetch_optional(&self.pool)
            .await
            .map_err(|_| DB)?
            .ok_or((StatusCode::NOT_FOUND, "Unknown server"))
    }
}

#[derive(Deserialize)]
struct Server {
    name: String,
    port: i32,
    heap: i32,
}
// Registration stores metadata only. The operator supplies the world
// directory and server.jar before the supervisor can launch Minecraft.
async fn register(
    State(c): State<App>,
    h: HeaderMap,
    Json(s): Json<Server>,
) -> Result<StatusCode, Error> {
    if !c.authorize(&h)? {
        return Err(FORBIDDEN);
    }
    sqlx::query("INSERT INTO servers(name,port,heap) VALUES ($1,$2,$3)")
        .bind(s.name)
        .bind(s.port)
        .bind(s.heap)
        .execute(&c.pool)
        .await
        .map_err(|e| {
            if e.as_database_error().is_some() {
                (
                    StatusCode::CONFLICT,
                    "Invalid or duplicate name, port or heap size",
                )
            } else {
                DB
            }
        })?;
    Ok(StatusCode::CREATED)
}
async fn list(State(c): State<App>, h: HeaderMap) -> Result<Json<Value>, Error> {
    let admin = c.authorize(&h)?;
    let rows: Vec<(String, i32, i32)> =
        sqlx::query_as("SELECT name,port,heap FROM servers ORDER BY port")
            .fetch_all(&c.pool)
            .await
            .map_err(|_| DB)?;
    // PostgreSQL keeps configuration across restarts. Ask the supervisor
    // for each current PID, process state and resident memory reading.
    let mut servers = vec![];
    for (name, port, heap) in rows {
        let result = rpc(&c.socket, format!("STATUS {name} {port}"))
            .await
            .unwrap_or_default();
        let mut fields = result.split_whitespace();
        let state = fields.next().unwrap_or("unavailable");
        let pid = fields.next().and_then(|x| x.parse::<u32>().ok());
        let rss = fields
            .next()
            .and_then(|x| x.parse::<u64>().ok())
            .unwrap_or(0);
        servers
            .push(json!({ "name":name,"port":port,"heap":heap,"state":state,"pid":pid,"rss":rss }));
    }
    Ok(Json(json!({"admin":admin,"servers":servers})))
}
// POST /api/servers/survival/start becomes e.g. START survival 25565 2048.
// Resolve the port and heap from the registry so clients only choose a name.
async fn action(
    State(c): State<App>,
    h: HeaderMap,
    Path((name, op)): Path<(String, String)>,
    body: String,
) -> Result<StatusCode, Error> {
    let admin = c.authorize(&h)?;
    let (port, heap) = c.lookup(&name).await?;
    let line = match op.as_str() {
        "start" => format!("START {name} {port} {heap}"),
        "stop" => format!("STOP {name} {port}"),
        "backup" if admin => format!("BACKUP {name} {port}"),
        "send" if admin => format!("SEND {name} {port} {body}"),
        _ => return Err(FORBIDDEN),
    };
    // The supervisor acknowledges the request before Minecraft finishes
    // loading. The console will show when the world is ready to join.
    rpc(&c.socket, line)
        .await
        .map_err(|e| (StatusCode::CONFLICT, e))?;
    Ok(StatusCode::NO_CONTENT)
}
// The first WebSocket message carries the admin key. After authentication,
// send a fresh console snapshot only when the supervisor's log tail changes.
async fn console(ws: WebSocketUpgrade, State(c): State<App>, Path(name): Path<String>) -> Response {
    ws.max_message_size(256).on_upgrade(move |mut stream|async move{
 let Ok(Some(Ok(Message::Text(token))))=tokio::time::timeout(Duration::from_secs(5),stream.recv()).await else{return};
 if c.role(&token)!=Ok(true){return}
 let Ok((port,_))=c.lookup(&name).await else{return};
 let mut previous=None;
 let mut interval=tokio::time::interval(Duration::from_millis(750));
 loop {
 tokio::select!{
 _=stream.recv()=>break,
 _=interval.tick()=>{
 let Ok(log)=rpc(&c.socket,format!("LOG {name} {port}")).await else{break};
 if previous.as_ref()!=Some(&log) {
 if !matches!(tokio::time::timeout(Duration::from_secs(3),stream.send(Message::Text(log.clone().into()))).await,Ok(Ok(()))){break}
 previous=Some(log);
 }
 }
 }
 }
 })
}
#[tokio::main]
async fn main() {
    let admin = env::var("ADMIN_KEY").expect("ADMIN_KEY");
    let friend = env::var("FRIEND_KEY").unwrap_or_default();
    assert!(
        admin.len() >= 24 && (friend.is_empty() || friend.len() >= 24) && admin != friend,
        "Use distinct keys of at least 24 characters"
    );
    let pool = PgPool::connect(&env::var("DATABASE_URL").expect("DATABASE_URL"))
        .await
        .unwrap();
    sqlx::migrate!().run(&pool).await.unwrap();
    let cfg = Arc::new(Config {
        pool,
        admin,
        friend,
        socket: env::var("SOCKET").unwrap_or("/run/overworld/control".into()),
    });
    let app = Router::new()
        .route("/api/servers", get(list).post(register))
        .route("/api/servers/{name}/{op}", post(action))
        .route("/api/console/{name}", get(console))
        .fallback_service(ServeDir::new("public"))
        .with_state(cfg);
    let listener =
        tokio::net::TcpListener::bind(env::var("BIND").unwrap_or("127.0.0.1:8080".into()))
            .await
            .unwrap();
    axum::serve(listener, app).await.unwrap();
}
