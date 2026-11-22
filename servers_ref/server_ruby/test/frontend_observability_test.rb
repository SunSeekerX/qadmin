require 'minitest/autorun'
require_relative '../app/lib/api_exception'
require_relative '../app/lib/redis_keys'
require_relative '../app/lib/frontend_observability'
require_relative '../app/services/frontend_observability_service'
class FrontendObservabilityTest < Minitest::Test
  def batch
    now=(Time.now.to_f*1000).floor
    {'project'=>'qadmin','app'=>'admin','environment'=>'production','release'=>'unit','sessionId'=>'unit','events'=>[{'id'=>'event','occurredAt'=>now,'updatedAt'=>now,'metric'=>'INP','value'=>100,'sampleClass'=>'baseline','sampleRate'=>1,'route'=>'/admin/test','device'=>'desktop','browser'=>'Chrome'}]}
  end
  def test_wire_rules
    assert_equal 1,FrontendObservability.batch(batch)['events'].size
    {'value'=>-1,'sampleRate'=>0,'device'=>['desktop'],'metric'=>'FID','route'=>'/secret?token=x'}.each{|k,v|b=batch;b['events'][0][k]=v;assert_raises(ApiException){FrontendObservability.batch(b)}}
    assert_equal 1000,FrontendObservability.query({'limit'=>'1000'})['limit']
    assert_raises(ApiException){FrontendObservability.query({'limit'=>'1001'})}
    nullable=batch
    %w[action pageSize status requestId traceId capabilities durationParts attribution].each{|key|nullable['events'][0][key]=nil}
    normalized=FrontendObservability.batch(nullable)['events'][0]
    assert_equal '',normalized['action'];assert_equal 0,normalized['pageSize'];assert_equal [],normalized['capabilities'];assert_equal({},normalized['attribution'])
    nullable['events'][0]['pageSize']=false
    assert_raises(ApiException){FrontendObservability.batch(nullable)}
  end
  def test_origins_config
    c=FrontendObservability.defaults
    c['alerts']['windowMinutes']=15.0
    assert_instance_of Integer,FrontendObservability.config(c)['alerts']['windowMinutes']
    assert FrontendObservability.allowed(c,'qadmin','https://host.test','https://host.test')
    refute FrontendObservability.allowed(c,'qadmin','https://evil.test','https://host.test')
    assert_raises(ApiException){FrontendObservability.config({'enabled'=>true,'projects'=>[]})}
  end
  def test_shared_histograms
    [[0.1,'0.1'],[200.0,'200'],[1e-6,'0.000001'],[0.1234567890123456,'0.1234567890123456']].each{|value,want|assert_equal want,FrontendObservabilityService.decimal(value)}
    JSON.parse(File.read(File.expand_path('../../../tests/fixtures/frontend_observability/histogram.json',__dir__)))['cases'].each do |c|
      next unless c['fraction']==0.75
      hist=c['values'].map{|v|[v['value']==0 ? 0 : 1+(Math.log(1+v['value']*(c['metric']=='CLS' ? 1000 : 1))/Math.log(1.01)).floor,v['count']]}
      value=FrontendObservabilityService.histogram(hist,c['values'].map{|v|v['value']}.max,c['metric'])
      assert_operator value,:>=,c['min'];assert_operator value,:<=,c['max']
    end
  end
  def test_shared_canonical_signature
    fixture=JSON.parse(File.read(File.expand_path('../../../tests/fixtures/frontend_observability/canonical_numbers.json',__dir__)))
    fixture['cases'].each{|r|assert_equal r['canonical'],FrontendObservabilityService.decimal(r['input']),r['name']}
    c=fixture['signatureCase'];signature=FrontendObservabilityService.signature(FrontendObservability.config(c['config']))
    assert_equal c['expectedSignature'],signature
    assert_equal c['expectedSha256'],Digest::SHA256.hexdigest(signature)
  end
end
