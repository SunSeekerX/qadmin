<?php
use Webman\Route;
use app\modules\monitor\frontend\FrontendController;
Route::post('/monitor/frontend/events',[FrontendController::class,'ingest']);
Route::options('/monitor/frontend/events',[FrontendController::class,'preflight']);
Route::get('/monitor/frontend/events',[FrontendController::class,'events']);
Route::get('/monitor/frontend/config',[FrontendController::class,'config']);
Route::put('/monitor/frontend/config',[FrontendController::class,'save']);
Route::get('/monitor/frontend/summary',[FrontendController::class,'summary']);
Route::get('/monitor/frontend/alerts',[FrontendController::class,'alerts']);
