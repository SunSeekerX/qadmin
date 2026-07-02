// swift-tools-version:5.9
import PackageDescription

// qadmin Swift 后端（Vapor 4）。与 NestJS 真值源共库部署：共享 MySQL + Redis，互认登录态。
// 依赖：Vapor(HTTP) + JWT(HS256 跨端互验) + MySQLKit/SQLKit(raw SQL，无 Fluent 关系映射) + Redis(RediStack)
//      + AsyncHTTPClient(代理健康检查经 HTTP/SOCKS5 代理隧道发请求，req.client 不支持 per-request 代理)。
let package = Package(
    name: "qadmin_server",
    platforms: [
        .macOS(.v13),
    ],
    dependencies: [
        .package(url: "https://github.com/vapor/vapor.git", from: "4.92.0"),
        .package(url: "https://github.com/vapor/jwt.git", from: "4.2.2"),
        .package(url: "https://github.com/vapor/mysql-kit.git", from: "4.7.0"),
        .package(url: "https://github.com/vapor/redis.git", from: "4.10.0"),
        .package(url: "https://github.com/apple/swift-crypto.git", "1.0.0" ..< "4.0.0"),
        .package(url: "https://github.com/swift-server/async-http-client.git", from: "1.19.0"),
    ],
    targets: [
        .executableTarget(
            name: "App",
            dependencies: [
                .product(name: "Vapor", package: "vapor"),
                .product(name: "JWT", package: "jwt"),
                .product(name: "MySQLKit", package: "mysql-kit"),
                .product(name: "Redis", package: "redis"),
                .product(name: "Crypto", package: "swift-crypto"),
                .product(name: "AsyncHTTPClient", package: "async-http-client"),
            ],
            swiftSettings: [
                .unsafeFlags(["-cross-module-optimization"], .when(configuration: .release)),
            ]
        ),
    ]
)
