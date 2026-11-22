require 'json'
require 'stringio'
require 'digest'
# Installed before Rack::Cors/parameter parsing; the collector alone has dynamic registered origins.
class FrontendObservabilityMiddleware
  def initialize(app) = @app=app
  def call(env)
    path=Env.api_global_prefix.to_s.sub(%r{/\z},'')+'/monitor/frontend/events'
    return @app.call(env) unless env['PATH_INFO']==path && %w[POST OPTIONS].include?(env['REQUEST_METHOD'])
    source=env['HTTP_ORIGIN'].to_s;scheme=env['rack.url_scheme']||'http'
    scheme=env['HTTP_X_FORWARDED_PROTO'] if %w[127.0.0.1 ::1].include?(env['REMOTE_ADDR'])&&%w[http https].include?(env['HTTP_X_FORWARDED_PROTO'])
    own=scheme+'://'+env['HTTP_HOST'].to_s;env['frontend.own_origin']=own
    c=FrontendObservabilityService.config
    return failure(403,'来源未开启前端采集') unless c['projects'].any?{|p|FrontendObservability.allowed(c,p['id'],source,own)}
    headers={'access-control-allow-origin'=>source,'access-control-allow-methods'=>'POST, OPTIONS','access-control-allow-headers'=>'Content-Type','access-control-max-age'=>'600','vary'=>'Origin'}
    return [204,headers,[]] if env['REQUEST_METHOD']=='OPTIONS'
    return failure(415,'仅支持 JSON',headers) unless env['CONTENT_TYPE'].to_s.split(';').first.to_s.strip.downcase=='application/json'
    return failure(413,'上报超过64KiB',headers) if env['CONTENT_LENGTH'].to_i>65536
    body=env['rack.input'].read(65537);return failure(413,'上报超过64KiB',headers) if body.bytesize>65536
    env['rack.input']=StringIO.new(body)
    k=FrontendObservabilityService.key('ingest:')+Digest::SHA256.hexdigest(env['REMOTE_ADDR'].to_s)+':'+(Time.now.to_i/60).to_s
    count=RedisConn.conn.eval("local n=redis.call('INCR',KEYS[1]);if n==1 then redis.call('EXPIRE',KEYS[1],60)end;return n",keys:[k],argv:[])
    return failure(429,'请求过于频繁',headers.merge('retry-after'=>'60')) if count>120
    status,response_headers,response_body=@app.call(env)
    [status,response_headers.merge(headers),response_body]
  rescue StandardError=>e
    warn e.full_message;failure(503,'性能监控暂不可用')
  end
  def failure(status,message,headers={}) = [status,headers.merge('content-type'=>'application/json'),[JSON.generate(code:status,msg:message)]]
end
