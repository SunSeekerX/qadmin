pub mod entities;
pub mod isay_dto;
pub mod isay_handler;
pub mod isay_service;

use axum::routing::{delete, get, post, put};
use axum::{Extension, Router};

use qadmin_core::auth::{RepeatSubmitOpt, RouteMetadata, perm};
use qadmin_infra::app_state::AppState;

pub fn public_routes(state: AppState) -> Router {
  Router::new()
    .route("/isay/public", get(isay_handler::public_list))
    .with_state(state)
}

pub fn routes(state: AppState) -> Router {
  let read_routes = Router::new()
    .route("/isay/list", get(isay_handler::list))
    .route("/isay/{id}", get(isay_handler::get_one))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:isay:query")),
      ..Default::default()
    }));

  let add_routes = Router::new()
    .route("/isay", post(isay_handler::add))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:isay:add")),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));

  let edit_routes = Router::new()
    .route("/isay", put(isay_handler::update))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:isay:edit")),
      repeat_submit: Some(RepeatSubmitOpt { interval: 5 }),
      ..Default::default()
    }));

  let remove_routes = Router::new()
    .route("/isay/{id}", delete(isay_handler::delete))

    .route_layer(Extension(RouteMetadata {
      required_perms: Some(perm("biz:isay:remove")),
      ..Default::default()
    }));

  read_routes
    .merge(add_routes)
    .merge(edit_routes)
    .merge(remove_routes)
    .with_state(state)
}
