<?php

namespace app\modules\login;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\PublicRoute;

// 登录认证控制器（薄壳）。captcha/login/logout 公开，getInfo/getRouters 需鉴权
class LoginController
{
    #[PublicRoute]
    public function captchaImage(Request $request): Response
    {
        // scene=register：租户自助注册强制下发验证码（防滥用）；其余场景按登录失败次数判定
        $scene = $request->get('scene');
        return Result::raw(LoginService::createImageCaptcha($request->getRealIp(), $scene === 'register'));
    }

    #[PublicRoute]
    public function checkCaptchaRequired(Request $request): Response
    {
        return Result::raw(['captchaRequired' => AuthService::loginAttempts($request->getRealIp()) >= 3]);
    }

    #[PublicRoute]
    public function login(Request $request): Response
    {
        // [人工决策-2026-06-29 14:45:33] 登录租户以 tenant-id 头为准；body tenantId 仅保留给前端/日志兼容，不参与后端租户判定
        $rawTenant = $request->header('tenant-id');
        $clientTenantId = is_numeric($rawTenant) ? (int) $rawTenant : null;
        $token = LoginService::login(
            (string) $request->post('username', ''),
            (string) $request->post('password', ''),
            $request->post('uuid'),
            $request->post('code'),
            $request->getRealIp(),
            (string) ($request->header('user-agent') ?? ''),
            $clientTenantId,
        );
        return Result::raw(['token' => $token]);
    }

    #[PublicRoute]
    public function logout(Request $request): Response
    {
        $auth = $request->header('authorization');
        if ($auth && str_starts_with($auth, 'Bearer ')) {
            LoginService::logout(substr($auth, 7));
        }
        return Result::ok();
    }

    public function sessionHeartbeat(Request $request): Response
    {
        return Result::data($request->adminSession);
    }

    public function getInfo(Request $request): Response
    {
        return Result::raw(LoginService::getInfo($request->userId));
    }

    public function getRouters(Request $request): Response
    {
        return Result::data(LoginService::getRouterByUser($request->userId));
    }
}
