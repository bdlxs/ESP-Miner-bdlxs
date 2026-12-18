import { ComponentFixture, TestBed } from '@angular/core/testing';

import { EditComponent } from './edit.component';
import { provideHttpClient } from '@angular/common/http';
import { provideToastr } from '@openng/ngx-toastr';
import { SystemApiService } from '../../services/system.service';
import { FormBuilder } from '@angular/forms';
import { of, throwError } from 'rxjs';
import { ToastrService } from '@openng/ngx-toastr';
import { provideRouter } from '@angular/router';

describe('EditComponent', () => {
  let component: EditComponent;
  let fixture: ComponentFixture<EditComponent>;

  beforeEach(() => {
    TestBed.configureTestingModule({
      declarations: [EditComponent],
      providers: [provideHttpClient(), provideToastr(), provideRouter([])]
    });
    fixture = TestBed.createComponent(EditComponent);
    component = fixture.componentInstance;
    fixture.detectChanges();
  });

  it('should create', () => {
    expect(component).toBeTruthy();
  });

  afterEach(() => { vi.restoreAllMocks(); });

  function setupCustom() {
    component.uri = 'http://miner.test';
    component.settingsUnlocked = true;
    component.defaultFrequency = 525;
    component.defaultVoltage = 1150;
    component.form = TestBed.inject(FormBuilder).group({ frequency: 625, coreVoltage: 1200, overheat_mode: 1 });
    vi.spyOn(TestBed.inject(ToastrService), 'success').mockImplementation(() => undefined as any);
    vi.spyOn(TestBed.inject(ToastrService), 'error').mockImplementation(() => undefined as any);
    return vi.spyOn(TestBed.inject(SystemApiService), 'updateSystem').mockReturnValue(of(true));
  }

  it('restores both ASIC defaults on the selected miner', () => {
    const patch = setupCustom();
    component.toggleOverclockMode(false);
    expect(patch).toHaveBeenCalledExactlyOnceWith(component.uri, {
      overclockEnabled: 0, frequency: 525, coreVoltage: 1150
    });
    expect(component.settingsUnlocked).toBe(false);
    expect(component.form.value.frequency).toBe(525);
  });

  it('keeps the previous settings if the reset fails', () => {
    setupCustom().mockReturnValue(throwError(() => new Error('offline')));
    component.toggleOverclockMode(false);
    expect(component.settingsUnlocked).toBe(true);
    expect(component.form.value.frequency).toBe(625);
  });

  it('never resends stale overclock values when clearing an alarm', () => {
    const patch = setupCustom();
    component.disableOverheatMode();
    expect(patch).toHaveBeenCalledExactlyOnceWith(component.uri, { overheat_mode: 0 });
  });

  it('omits unchanged ASIC settings after a possible thermal recovery', () => {
    const patch = setupCustom();
    component.form.addControl('minFanSpeed', TestBed.inject(FormBuilder).control(25));
    component.updateSystem();
    expect(patch).toHaveBeenCalledExactlyOnceWith(component.uri, { minFanSpeed: 25 });
  });

  it('does not clear thermal protection on save', () => {
    const patch = setupCustom();
    component.form.controls['frequency'].markAsDirty();
    component.form.controls['coreVoltage'].markAsDirty();
    component.updateSystem();
    expect(patch).toHaveBeenCalledExactlyOnceWith(component.uri, {
      frequency: 625, coreVoltage: 1200, overclockEnabled: 1
    });
  });
});
