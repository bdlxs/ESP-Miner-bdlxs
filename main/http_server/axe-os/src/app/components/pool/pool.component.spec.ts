import {ComponentFixture, TestBed} from '@angular/core/testing';
import {firstValueFrom, of} from 'rxjs';
import {AppModule} from '../../app.module';
import {SystemInfo} from '../../generated';
import {SystemApiService} from '../../services/system.service';
import {PoolComponent} from './pool.component';

describe('Pool coin selection', () => {
  let service: SystemApiService;
  let info: SystemInfo;
  let fixture: ComponentFixture<PoolComponent>;

  beforeEach(async () => {
    TestBed.configureTestingModule({imports: [AppModule]});
    service = TestBed.inject(SystemApiService);
    info = await firstValueFrom(service.getInfo());
  });

  function create() {
    vi.spyOn(service, 'getInfo').mockReturnValue(of(info));
    fixture = TestBed.createComponent(PoolComponent);
    fixture.detectChanges();
    return fixture.componentInstance;
  }

  it('defaults older firmware to Auto and sends independent numeric primary/fallback coins', () => {
    Reflect.deleteProperty(info, 'stratumCoin');
    Reflect.deleteProperty(info, 'fallbackStratumCoin');
    const component = create();
    expect(component.form.get('stratumCoin')?.value).toBe(0);
    expect(component.form.get('fallbackStratumCoin')?.value).toBe(0);
    component.form.patchValue({stratumCoin: 7, fallbackStratumCoin: 8});
    const save = vi.spyOn(service, 'updateSystem').mockReturnValue(of(null));
    component.updateSystem();
    expect(save).toHaveBeenCalledWith('', expect.objectContaining({stratumCoin: 7, fallbackStratumCoin: 8}));
    expect(save.mock.calls[0][1]).not.toHaveProperty('stratumPassword');
    expect(save.mock.calls[0][1]).not.toHaveProperty('fallbackStratumPassword');
  });

  it('preserves explicit DigiByte and Peercoin choices on load', () => {
    Object.assign(info, {stratumCoin: 3, fallbackStratumCoin: 2});
    const component = create();
    expect(component.form.get('stratumCoin')?.value).toBe(3);
    expect(component.form.get('fallbackStratumCoin')?.value).toBe(2);
    expect(component.form.pristine).toBe(true);
    expect(fixture.nativeElement.querySelectorAll('select[id$=Coin]')).toHaveLength(2);
  });

  it('rejects fractional and out-of-range coin choices', () => {
    const component = create();
    for (const value of [-1, 11, 2.5, '4']) {
      component.form.get('stratumCoin')?.setValue(value);
      expect(component.form.get('stratumCoin')?.invalid).toBe(true);
    }
    for (const value of [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10]) {
      component.form.get('stratumCoin')?.setValue(value);
      expect(component.form.get('stratumCoin')?.valid).toBe(true);
    }
  });

  it('persists a named profile without a password and loads it into the chosen pool only', () => {
    const storageKey = `axeos.poolProfiles.v1.${info.macAddr}`;
    localStorage.removeItem(storageKey);
    const component = create();
    try {
      component.form.patchValue({stratumURL: 'pool.example', stratumPort: 8888, stratumCoin: 6, stratumPassword: 'private-test-value'});
      component.profileNames.stratum = 'Bitcoin Cash II';
      component.saveProfile('stratum');
      const saved = JSON.parse(localStorage.getItem(storageKey)!);
      expect(saved).toHaveLength(1);
      expect(saved[0].settings).toMatchObject({URL: 'pool.example', Port: 8888, Coin: 6});
      expect(JSON.stringify(saved)).not.toContain('private-test-value');
      expect(saved[0].settings).not.toHaveProperty('Password');
      component.loadProfile('fallbackStratum', 'Bitcoin Cash II');
      expect(component.form.value).toMatchObject({
        stratumPassword: 'private-test-value', fallbackStratumURL: 'pool.example',
        fallbackStratumPort: 8888, fallbackStratumCoin: 6, fallbackStratumPassword: ''
      });
      expect(component.form.get('fallbackStratumPassword')?.invalid).toBe(true);
      component.deleteProfile('Bitcoin Cash II');
      expect(JSON.parse(localStorage.getItem(storageKey)!)).toEqual([]);
    } finally {
      localStorage.removeItem(storageKey);
    }
  });

  it('offers Litecoin Cash as a coin without a BCMonster preset', () => {
    const c = create();
    fixture.detectChanges();
    const select: HTMLSelectElement = fixture.nativeElement.querySelector('#stratumCoin');
    expect([...select.options].map(option => option.textContent?.trim())).toContain('Litecoin Cash (LCC)');
    expect(c.coinOptions.find(coin => coin.value === 9)?.label).toBe('Litecoin Cash (LCC)');
    expect(c.bcmonsterCoins.some(coin => coin.value === 9)).toBe(false);
    c.form.get('stratumCoin')!.setValue(9);
    expect(c.form.get('stratumCoin')!.valid).toBe(true);
  });

  it('offers BDLXS as a coin without a BCMonster preset', () => {
    const c = create();
    fixture.detectChanges();
    const select: HTMLSelectElement = fixture.nativeElement.querySelector('#stratumCoin');
    expect([...select.options].map(option => option.textContent?.trim())).toContain('BDLXS (BXL)');
    expect(c.coinOptions.find(coin => coin.value === 10)?.label).toBe('BDLXS (BXL)');
    expect(c.bcmonsterCoins.some(coin => coin.value === 10)).toBe(false);
    c.form.get('stratumCoin')!.setValue(10);
    expect(c.form.get('stratumCoin')!.valid).toBe(true);
  });

  it('accepts 0 or at least the ASIC difficulty as suggested difficulty', () => {
    const c = create();
    for (const pool of ['stratum', 'fallbackStratum']) {
      const control = c.form.get(pool + 'SuggestedDifficulty')!;
      for (const value of [0, 256, 65535]) {
        control.setValue(value);
        expect(control.valid).toBe(true);
      }
      for (const value of [1, 100, 255, -1, 65536, 1000.5]) {
        control.setValue(value);
        expect(control.valid).toBe(false);
      }
    }
  });

  it('prefills zpool TLS for the selected role and requires a payout wallet before saving', () => {
    const c = create();
    const update = vi.spyOn(service, 'updateSystem');
    const primaryHost = c.form.get('stratumURL')?.value;
    c.useZpoolPreset('fallbackStratum');
    fixture.detectChanges();
    expect(c.form.get('stratumURL')?.value).toBe(primaryHost);
    expect(c.form.value).toMatchObject({
      fallbackStratumURL: 'sha256.eu.mine.zpool.ca', fallbackStratumPort: 53333,
      fallbackStratumTLS: 1, fallbackStratumUser: '', fallbackStratumPassword: 'c=BTC',
      fallbackStratumCoin: 0, fallbackStratumSuggestedDifficulty: info.fallbackStratumSuggestedDifficulty
    });
    expect(c.form.invalid).toBe(true);
    expect(c.isZpool('fallbackStratum')).toBe(true);
    expect(update).not.toHaveBeenCalled();
    c.onUrlChange('fallbackStratum');
    expect(c.form.get('fallbackStratumTLS')?.value).toBe(1);
  });

  it('uses the selected BCMonster port and requires a fresh wallet for each role', () => {
    const c = create();
    const primary = c.form.get('stratumURL')?.value;
    const fallbackSelect: HTMLSelectElement = fixture.nativeElement.querySelector('#fallbackStratumPreset');
    expect([...fallbackSelect.options].map(option => option.value)).toEqual([
      '', '3333', '1111', '4444', '3555', '7777', '8888', '2222', '5555',
      '3335', '1113', '4446', '3557', '7779', '8890', '2224', '5557', 'zpool'
    ]);
    const fallbackButton: HTMLButtonElement = fixture.nativeElement.querySelector('button[aria-controls="fallbackStratumPanel"]');
    fallbackButton.click();
    fixture.detectChanges();
    expect(fallbackButton.getAttribute('aria-pressed')).toBe('true');
    expect(fallbackSelect.closest('section')?.hidden).toBe(false);
    expect(fixture.nativeElement.querySelector('#stratumPanel').hidden).toBe(true);
    fallbackSelect.value = '2224';
    fallbackSelect.dispatchEvent(new Event('change'));
    fixture.detectChanges();
    expect(c.form.get('stratumURL')?.value).toBe(primary);
    expect(c.form.value).toMatchObject({
      fallbackStratumURL: 'stratum.bcmonster.com', fallbackStratumPort: 2224,
      fallbackStratumTLS: 0, fallbackStratumUser: '', fallbackStratumPassword: 'x',
      fallbackStratumCoin: 7, fallbackStratumDecodeCoinbase: true,
      fallbackStratumSuggestedDifficulty: info.fallbackStratumSuggestedDifficulty
    });
    const saveButton: HTMLButtonElement = fixture.nativeElement.querySelector('button.btn-primary');
    expect(saveButton.disabled).toBe(true);
    expect(fallbackSelect.value).toBe('');

    const primarySelect: HTMLSelectElement = fixture.nativeElement.querySelector('#stratumPreset');
    primarySelect.value = '2222';
    primarySelect.dispatchEvent(new Event('change'));
    expect(c.form.value).toMatchObject({
      stratumURL: 'stratum.bcmonster.com', stratumPort: 2222, stratumCoin: 7, stratumUser: '',
      fallbackStratumPort: 2224, fallbackStratumCoin: 7
    });

    primarySelect.value = '5555';
    primarySelect.dispatchEvent(new Event('change'));
    expect(c.form.value).toMatchObject({
      stratumURL: 'stratum.bcmonster.com', stratumPort: 5555, stratumCoin: 8, stratumUser: '',
      fallbackStratumPort: 2224, fallbackStratumCoin: 7
    });
  });

});
