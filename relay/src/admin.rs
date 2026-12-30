use std::sync::Arc;

use axum::extract::{Query, Request, State};
use axum::http::{header, HeaderValue, StatusCode};
use axum::middleware::{self, Next};
use axum::response::{Html, IntoResponse, Response};
use axum::routing::get;
use axum::{Json, Router};
use base64::engine::general_purpose::STANDARD as BASE64_STD;
use base64::Engine;
use serde::Deserialize;

use crate::config::ct_eq_secret;
use crate::logbuf::LogLevel;
use crate::AppState;

const ADMIN_HTML: &str = include_str!("admin_ui.html");

#[derive(Debug, Deserialize)]
pub struct LogsQuery {
    pub level: Option<String>,
    pub limit: Option<usize>,
}

/// Build the fail-closed `/admin` router. Caller must only mount when `state.config.admin_enabled()`.
pub fn admin_router(state: Arc<AppState>) -> Router<Arc<AppState>> {
    Router::new()
        .route("/admin", get(admin_index))
        .route("/admin/", get(admin_index))
        .route("/admin/api/stats", get(admin_stats))
        .route("/admin/api/nodes", get(admin_nodes))
        .route("/admin/api/usage", get(admin_usage))
        .route("/admin/api/logs", get(admin_logs))
        .route_layer(middleware::from_fn_with_state(state, require_admin_auth))
}

async fn require_admin_auth(
    State(state): State<Arc<AppState>>,
    req: Request,
    next: Next,
) -> Response {
    if is_authorized(&state, &req) {
        return next.run(req).await;
    }

    state.metrics.inc_auth_failure();
    state
        .logs
        .warn("admin", format!("unauthorized request to {}", req.uri().path()));

    let has_basic = state.config.admin_user.is_some() && state.config.admin_pass.is_some();
    let challenge = if has_basic {
        "Basic realm=\"lightsout-relay\""
    } else {
        "Bearer realm=\"lightsout-relay\""
    };

    let mut resp = (
        StatusCode::UNAUTHORIZED,
        Json(serde_json::json!({ "error": "unauthorized" })),
    )
        .into_response();
    if let Ok(val) = HeaderValue::from_str(challenge) {
        resp.headers_mut().insert(header::WWW_AUTHENTICATE, val);
    }
    resp
}

fn is_authorized(state: &AppState, req: &Request) -> bool {
    let headers = req.headers();

    if let Some(expected_token) = state.config.admin_token.as_deref() {
        if let Some(token) = headers
            .get("x-admin-token")
            .and_then(|v| v.to_str().ok())
            .map(str::trim)
        {
            if !token.is_empty() && ct_eq_secret(token, expected_token) {
                return true;
            }
        }
        if let Some(auth) = headers
            .get(header::AUTHORIZATION)
            .and_then(|v| v.to_str().ok())
        {
            if let Some(token) = auth
                .strip_prefix("Bearer ")
                .or_else(|| auth.strip_prefix("bearer "))
                .map(str::trim)
            {
                if !token.is_empty() && ct_eq_secret(token, expected_token) {
                    return true;
                }
            }
        }
    }

    if let (Some(exp_user), Some(exp_pass)) = (
        state.config.admin_user.as_deref(),
        state.config.admin_pass.as_deref(),
    ) {
        if let Some(auth) = headers
            .get(header::AUTHORIZATION)
            .and_then(|v| v.to_str().ok())
        {
            if let Some(b64) = auth
                .strip_prefix("Basic ")
                .or_else(|| auth.strip_prefix("basic "))
                .map(str::trim)
            {
                if let Ok(decoded) = BASE64_STD.decode(b64) {
                    if let Ok(creds) = std::str::from_utf8(&decoded) {
                        if let Some((user, pass)) = creds.split_once(':') {
                            let user_ok = ct_eq_secret(user, exp_user);
                            let pass_ok = ct_eq_secret(pass, exp_pass);
                            if user_ok && pass_ok {
                                return true;
                            }
                        }
                    }
                }
            }
        }
    }

    false
}

async fn admin_index() -> impl IntoResponse {
    (
        [(
            header::CACHE_CONTROL,
            HeaderValue::from_static("no-store, max-age=0"),
        )],
        Html(ADMIN_HTML),
    )
}

async fn admin_stats(State(state): State<Arc<AppState>>) -> impl IntoResponse {
    let snap = state.metrics.snapshot();
    Json(serde_json::json!({
        "mode": state.config.mode.as_str(),
        "version": env!("CARGO_PKG_VERSION"),
        "node_id": state.config.node_id,
        "region": state.config.node_region,
        "turn_auth_enabled": state.config.turn_secret.is_some(),
        "active_nodes": state.registry.count_active(),
        "cache": state.cache_stats(),
        "index_jobs": state.jobs.index_len(),
        "metrics": snap,
    }))
}

async fn admin_nodes(State(state): State<Arc<AppState>>) -> impl IntoResponse {
    let nodes = state.registry.list_active();
    Json(serde_json::json!({
        "count": nodes.len(),
        "nodes": nodes,
    }))
}

async fn admin_usage(State(state): State<Arc<AppState>>) -> impl IntoResponse {
    Json(state.limits.snapshot())
}

async fn admin_logs(
    State(state): State<Arc<AppState>>,
    Query(q): Query<LogsQuery>,
) -> impl IntoResponse {
    let level = LogLevel::parse_opt(q.level.as_deref());
    let limit = q.limit.unwrap_or(200);
    let entries = state.logs.list(level, limit);
    Json(serde_json::json!({
        "count": entries.len(),
        "entries": entries,
    }))
}
